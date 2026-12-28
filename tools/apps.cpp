// Finds the apps in user/apps/ and works out how to build them. The makefile in
// user/ runs this first, from there. Every app is a folder with an app.json:
//
//   {
//       "name": "Draw",                  what people see. Without it, the folder's name
//       "description": "Draw pictures",
//       "language": "python",            or "c++" or "c", which can be mixed
//       "main": "main.py",               Python only: where it starts
//       "flags": "-DFAST",              C++ only: more options for the compiler
//       "color": "#0F766E",
//       "icon": "icon.png",              a picture in the app's folder
//       "launcher": true,                false leaves it out of the launcher
//       "private": false                 true: only other programs can open it
//   }
//
// Text files in an app's help/ folder are pages for a help app: their first line is
// the title. They're in order of file name.
//
// An app with a mistake in it is left out, so that it can't stop the rest of scone from being built. The
// makefile keeps what the compiler said about the ones it couldn't build in obj/failed/.
//
// It writes these, and only touches them if something changed:
//   obj/apps.mk         what each C++ app is made of
//   obj/apps.cpp        installed_apps, help_pages and left_out_apps in scone.h
//   obj/left_out.txt    what isn't in this build and why, to show at the end of it
//   obj/python.S        every Python file, and the other files that go with them
//   obj/apps/NAME.S     the other files of a C++ app
//   obj/icons.S         app_icons in lib/embedded.h, with the pixels in obj/icons/
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#include "../user/lib/stb_image.h"
namespace fs = std::filesystem;
using std::string, std::vector;

// Something's wrong with the app that's being looked at, so it's left out.
[[noreturn, gnu::format(printf, 1, 2)]] static void stop(const char *format, ...) {
    char text[2048];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    throw std::runtime_error(text);
}

static string read(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

static void write(const string &path, const string &text) {
    if (fs::exists(path) && read(path) == text) return;
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// ---- app.json: one flat { "key": value } where values are text, true or false ----

struct Value { bool is_text, on; string text; int line; };

struct Json {
    string path, s;
    size_t at = 0;
    int line = 1;

    [[noreturn]] void bad(const string &what) { stop("%s, line %d: %s", path.c_str(), line, what.c_str()); }
    char peek() {
        while (at < s.size() && isspace(static_cast<unsigned char>(s[at]))) if (s[at++] == '\n') line++;
        return at < s.size() ? s[at] : '\0';
    }
    string text() {
        string out;
        for (at++; ; at++) {
            if (at >= s.size() || s[at] == '\n') bad("this text has no closing \"");
            if (s[at] == '"') { at++; return out; }
            if (s[at] != '\\') { out += s[at]; continue; }
            switch (at + 1 < s.size() ? s[++at] : '\0') {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case '"': case '\\': case '/': out += s[at]; break;
            default: bad("the only \\ codes that work here are \\\" \\\\ \\/ \\n and \\t");
            }
        }
    }
    std::map<string, Value> parse() {
        std::map<string, Value> out;
        if (s.rfind("\xEF\xBB\xBF", 0) == 0) at = 3;
        if (peek() != '{') bad("it should start with {");
        at++;
        if (peek() == '}') at++;
        else for (;;) {
            if (peek() == '}') bad("there's a comma before this }, but nothing after the comma");
            if (peek() != '"') bad("expected a name in quotes, like \"name\"");
            string key = text();
            if (out.count(key)) bad("\"" + key + "\" is in here twice");
            if (peek() != ':') bad("expected a : after \"" + key + "\"");
            at++;
            Value v = {false, false, "", line};
            if (peek() == '"') { v.line = line; v.is_text = true; v.text = text(); }
            else if (!s.compare(at, 4, "true")) { v.line = line; v.on = true; at += 4; }
            else if (!s.compare(at, 5, "false")) { v.line = line; at += 5; }
            else bad("\"" + key + "\" should be text in quotes, true or false");
            out[key] = v;
            char c = peek();
            if (c == ',') { at++; continue; }
            if (c == '}') { at++; break; }
            line = v.line;
            bad("expected a , or a } after \"" + key + "\"");
        }
        if (peek()) bad("there's something after the last }");
        return out;
    }
};

// ---- apps ----

struct Page { string path, title, text; };

struct App {
    string id, name, description, main, flags, icon, color = "0x0B3B36";
    bool python = false, launcher = true, hidden = false;
    vector<string> sources, files;          // from user/, sorted
    string pixels;                          // of the icon
    int icon_size = 0;
    vector<Page> pages;
};

static bool ends(const string &s, const char *with) {
    string w = with;
    return s.size() >= w.size() && !s.compare(s.size() - w.size(), w.size(), w);
}

static bool is_code(const string &s) {
    return ends(s, ".py") || ends(s, ".cpp") || ends(s, ".c") || ends(s, ".h") || ends(s, ".hpp");
}

// scone's text is ASCII, but editors like to put in curly quotes and long dashes.
static Page load_page(const string &path) {
    static const std::pair<const char *, const char *> plain[] = {
        {"\u2018", "'"}, {"\u2019", "'"}, {"\u201C", "\""}, {"\u201D", "\""}, {"\u2013", "-"}, {"\u2014", "-"},
        {"\u2026", "..."}, {"\u2022", "*"}, {"\u00A0", " "}, {"\uFEFF", ""}, {"\r", ""}, {"\t", "    "}};
    string s = read(path), text;
    int line = 1;
    for (size_t i = 0; i < s.size(); ) {
        bool found = false;
        for (auto &[from, to] : plain)
            if (!s.compare(i, strlen(from), from)) { text += to; i += strlen(from); found = true; break; }
        if (found) continue;
        if ((s[i] < 32 && s[i] != '\n') || s[i] == 127)     // the bytes of other characters are negative
            stop("%s, line %d: there's a character here that scone can't show. Use plain letters and symbols, and save it as UTF-8",
                 path.c_str(), line);
        if (s[i] == '\n') line++;
        text += s[i++];
    }
    auto trim = [](const string &t, const char *start) {
        size_t from = t.find_first_not_of(start), to = t.find_last_not_of(" \n");
        return from == string::npos ? string() : t.substr(from, to + 1 - from);
    };
    text = trim(text, "\n");
    size_t end = std::min(text.find('\n'), text.size());
    string title = trim(text.substr(0, end), "# ");         // "# Title" works too
    if (!text.empty() && title.empty()) stop("%s: its first line should be the title", path.c_str());
    return {path, title, trim(text.substr(end), "\n")};
}

static void find_files(App &a) {
    string root = "apps/" + a.id + "/";
    for (auto i = fs::recursive_directory_iterator(root); i != fs::recursive_directory_iterator(); ++i) {
        string path = i->path().generic_string(), leaf = i->path().filename().string();
        if (leaf[0] == '.' || leaf == "__pycache__") { if (i->is_directory()) i.disable_recursion_pending(); continue; }
        if (!i->is_regular_file() || path == root + "app.json") continue;
        if (path.rfind(root + "help/", 0) == 0 && !is_code(leaf)) {
            if (!ends(leaf, ".txt") && !ends(leaf, ".md")) stop("%s: help pages are text, so they should end in .txt or .md", path.c_str());
            Page page = load_page(path);
            if (page.title.empty()) fprintf(stderr, "Skipping user/%s: there's nothing in it yet\n", path.c_str());
            else a.pages.push_back(page);
            continue;
        }
        for (char c : path) if (isspace(static_cast<unsigned char>(c)) || strchr("$#%:;\\\"'", c))
            stop("%s: the names of an app's files can't have spaces or any of $ # %% : ; \\ \" ' in them", path.c_str());
        if (a.python ? ends(leaf, ".py") : ends(leaf, ".cpp") || ends(leaf, ".c")) a.sources.push_back(path);
        else if (!is_code(leaf)) a.files.push_back(path);
    }
    std::sort(a.sources.begin(), a.sources.end());
    if (!a.python)
        for (const string &s : a.sources)
            if (ends(s, ".c") && std::binary_search(a.sources.begin(), a.sources.end(), s + "pp"))
                stop("%s: there's a %spp too, and they can't have the same name", s.c_str(), s.c_str());
    std::sort(a.files.begin(), a.files.end());
    std::sort(a.pages.begin(), a.pages.end(), [](const Page &x, const Page &y) { return x.path < y.path; });
}

static bool is_command(const string &id) {
    for (auto &f : fs::directory_iterator("commands"))
        if (f.path().extension() == ".cpp" && ("\n" + read(f.path())).find("\nCOMMAND(" + id + ",") != string::npos) return true;
    return false;
}

static string load_icon(const string &path, int *size);

static App load(const string &id, const vector<string> &taken) {
    App a;
    a.id = a.name = id;
    string folder = "apps/" + id;
    for (char c : id) if (!isalnum(static_cast<unsigned char>(c)) && c != '_')
        stop("%s: an app's folder can only have letters, numbers and _ in its name, as you type it to start the app", folder.c_str());
    if (std::find(taken.begin(), taken.end(), id) != taken.end()) stop("%s: that name is taken by the system", folder.c_str());
    if (is_command(id))
        stop("%s: \"%s\" is already a command (in user/commands/), so typing it wouldn't start this. Call the folder something\n"
             "else. The \"name\" in its app.json can be anything.", folder.c_str(), id.c_str());

    Json json = {folder + "/app.json", read(folder + "/app.json")};
    auto values = json.parse();
    auto wrong = [&](const Value &v, const string &what) { json.line = v.line; json.bad(what); };
    string language;
    for (auto &[key, v] : values) {
        bool wants_text = key != "launcher" && key != "private";
        if (key != "name" && key != "description" && key != "language" && key != "main" && key != "flags" && key != "color" && key != "icon" && wants_text)
            wrong(v, "there's no setting called \"" + key + "\". They are: name, description, language, main, flags, color, icon, launcher, private");
        if (v.is_text != wants_text) wrong(v, "\"" + key + "\" should be " + (wants_text ? "text in quotes" : "true or false, without quotes"));
        if (key == "name") a.name = v.text;
        if (key == "description") a.description = v.text;
        if (key == "language") language = v.text;
        if (key == "main") a.main = v.text;
        if (key == "icon") a.icon = v.text;
        if (key == "flags") {
            a.flags = v.text;
            if (v.text.find_first_of("$#%:;\\\"'`|&<>()\n\t") != string::npos) wrong(v, "\"flags\" has a symbol in it that can't be used here");
        }
        if (key == "launcher") a.launcher = v.on;
        if (key == "private") a.hidden = v.on;
        if (key == "color") {
            if (v.text.size() != 7 || v.text[0] != '#' || v.text.find_first_not_of("0123456789abcdefABCDEF", 1) != string::npos)
                wrong(v, "\"color\" should look like \"#0F766E\"");
            a.color = "0x" + v.text.substr(1);
        }
    }
    if (language.empty()) stop("%s/app.json: it needs a \"language\", which is \"python\", \"c++\" or \"c\"", folder.c_str());
    if (language != "python" && language != "c++" && language != "c") wrong(values["language"], "\"language\" should be \"python\", \"c++\" or \"c\"");
    a.python = language == "python";
    if (a.python && !a.flags.empty()) wrong(values["flags"], "\"flags\" is only for C++");
    if (!a.python && !a.main.empty()) wrong(values["main"], "\"main\" is only for Python. In C++, every .cpp and .c in the folder is used, and it starts at main()");
    if (!a.python && id.size() > 15) stop("%s: the name of a C++ app can be at most 15 letters", folder.c_str());
    if (a.python && a.main.empty()) a.main = "main.py";
    if (id[0] == '_') a.hidden = true;
    find_files(a);
    if (!a.icon.empty() && !std::binary_search(a.files.begin(), a.files.end(), folder + "/" + a.icon))
        wrong(values["icon"], "\"icon\" should be a picture in this app's folder, and there's no \"" + a.icon + "\" in it");
    if (!a.icon.empty()) a.pixels = load_icon(folder + "/" + a.icon, &a.icon_size);
    if (a.python) {
        if (std::find(a.sources.begin(), a.sources.end(), folder + "/" + a.main) == a.sources.end())
            stop("%s: there's no %s in it, which is where it should start", folder.c_str(), a.main.c_str());
        for (const char *name : {"math", "random", "time", "scone", "fb"})
            if (fs::exists(folder + "/" + name + ".py"))
                stop("%s/%s.py: call it something else, as Python already has a module called %s", folder.c_str(), name, name);
    } else if (a.sources.empty()) stop("%s: there are no .cpp or .c files in it", folder.c_str());
    return a;
}

// Nothing in it yet, as when you've only just made the file.
static bool unfinished(const App &a) {
    if (a.python) return fs::is_empty("apps/" + a.id + "/" + a.main);
    return std::all_of(a.sources.begin(), a.sources.end(), [](const string &s) { return fs::is_empty(s); });
}

// As C++ and the assembler both write it. Octal, because hexadecimal codes don't end by themselves.
static string quote(const string &s) {
    string out = "\"";
    char code[8];
    for (char c : s) {
        if (c >= 32 && c < 127 && c != '"' && c != '\\') { out += c; continue; }
        snprintf(code, sizeof code, "\\%03o", static_cast<unsigned char>(c));
        out += code;
    }
    return out + "\"";
}

// Puts files in the table that find_embedded() looks in: struct Embedded in lib/embedded.h.
static string embed(const vector<std::pair<string, string>> &files) {
    string out;
    int n = 0;
    for (auto &[name, path] : files) {
        string i = std::to_string(n++);
        out += ".section .rodata\nn" + i + ": .asciz " + quote(name) + "\n.balign 16\ns" + i + ": .incbin " + quote(path) + "\ne" + i + ": .byte 0\n"
             + ".section .embedded,\"a\"\n.quad n" + i + ", s" + i + ", e" + i + "\n";
    }
    return out + ".section .note.GNU-stack,\"\",@progbits\n";
}

// An icon as scone draws it: a square of 0xAARRGGBB colours. Big pictures are made smaller here, so they
// don't take up memory there, and ones that aren't square get see-through edges.
static string load_icon(const string &path, int *size) {
    const int biggest = 128;
    string file = read(path);
    int w, h, channels;
    stbi_uc *from = stbi_load_from_memory(reinterpret_cast<const stbi_uc *>(file.data()), static_cast<int>(file.size()), &w, &h, &channels, 4);
    if (!from) stop("%s: this can't be an icon, as it isn't a PNG, JPEG, BMP or GIF that scone can read", path.c_str());
    int longest = std::max(w, h), side = std::min(longest, biggest);
    double scale = static_cast<double>(longest) / side;
    string out;
    for (int y = 0; y < side; y++) for (int x = 0; x < side; x++) {
        // The average of what's under this pixel, where see-through parts don't count towards the colour.
        double left = x * scale - (longest - w) / 2, top = y * scale - (longest - h) / 2, sum[4] = {};
        for (int v = std::max(0, static_cast<int>(floor(top))); v < h && v < top + scale; v++)
            for (int u = std::max(0, static_cast<int>(floor(left))); u < w && u < left + scale; u++) {
                const stbi_uc *p = from + (static_cast<size_t>(v) * w + u) * 4;
                double part = (std::min(u + 1.0, left + scale) - std::max<double>(u, left)) * (std::min(v + 1.0, top + scale) - std::max<double>(v, top)) * p[3];
                for (int i = 0; i < 3; i++) sum[i] += part * p[i];
                sum[3] += part;
            }
        for (int i : {2, 1, 0}) out += static_cast<char>(sum[3] > 0 ? std::min(255L, lround(sum[i] / sum[3])) : 0);
        out += static_cast<char>(std::min(255L, lround(sum[3] / (scale * scale))));
    }
    stbi_image_free(from);
    *size = side;
    return out;
}

// What went wrong, from everything the compiler said.
static string reason(const string &log, const string &id) {
    auto plain = [&](string s) {            // without the folder, and only what scone can show
        string folder = "apps/" + id + "/", out;
        for (size_t at; (at = s.find(folder)) != string::npos; ) s.erase(at, folder.size());
        for (char c : s) if (c >= 32 && c < 127) out += c;
        return out.size() > 200 ? out.substr(0, 197) + "..." : out;
    };
    std::istringstream lines(log);
    for (string line; std::getline(lines, line); ) {
        // file.cpp:10:5: error: something
        size_t error = line.find(" error: "), file = line.find(':');
        if (error != string::npos && file < error) {
            string what = line.substr(error + 8), number = line.substr(file + 1, line.find(':', file + 1) - file - 1);
            bool numbered = !number.empty() && number.find_first_not_of("0123456789") == string::npos;
            return plain(line.substr(0, file) + (numbered ? ", line " + number : "") + ": " + what);
        }
        // ... undefined reference to `name'
        auto name = [&](const char *before) {
            size_t at = line.find(before);
            if (at == string::npos) return string();
            at += strlen(before);
            size_t end = line.find('\'', at);
            return line.substr(at, end == string::npos ? end : end - at);
        };
        string missing = name("undefined reference to `"), twice = name("multiple definition of `");
        if (missing == "main") return "it has no main(), which is where it should start";
        if (!missing.empty()) return plain("it uses " + missing + ", but nothing defines that");
        if (!twice.empty()) return plain(twice + " is defined more than once");
    }
    return "it couldn't be built";
}

int main(int argc, char **argv) {
    vector<string> taken(argv + 1, argv + argc), ids;
    string notes;
    vector<std::pair<string, string>> left_out;     // the app, and why
    for (const char *old : {"programs", "scripts"})
        if (fs::is_directory(old))
            for (auto &f : fs::directory_iterator(old))
                if (f.path().extension() == ".cpp" || f.path().extension() == ".py")
                    notes += "  user/" + f.path().generic_string() + ": apps are folders in user/apps/ now. If your editor still had the old file\n"
                             "    open and saved it, move your changes to user/apps/" + f.path().stem().string() + "/ and delete this one.\n";
    for (auto &f : fs::directory_iterator("apps")) {
        string id = f.path().filename().string();
        if (id[0] == '.') continue;
        if (!f.is_directory()) { notes += "  user/apps/" + id + ": every app needs a folder of its own, with an app.json in it\n"; continue; }
        if (!fs::exists(f.path() / "app.json")) {
            notes += "  " + id + ": there's no app.json in it\n";
            continue;
        }
        ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());

    vector<App> apps;
    for (const string &id : ids) {
        try {
            App a = load(id, taken);
            if (unfinished(a)) notes += "  " + id + ": there's no code in it yet\n";
            else apps.push_back(a);
        } catch (const std::exception &e) {
            string why = e.what(), folder = "apps/" + id;
            if (!why.compare(0, folder.size(), folder)) why.erase(0, folder.size() + (why[folder.size()] == '/' ? 1 : 2));
            left_out.push_back({id, why});
        }
    }
    // Forget what the compiler said about apps that aren't there any more.
    if (fs::is_directory("obj/failed")) {
        vector<fs::path> old;
        for (auto &f : fs::directory_iterator("obj/failed"))
            if (std::none_of(apps.begin(), apps.end(), [&](const App &a) { return !a.python && f.path().filename() == a.id; })) old.push_back(f.path());
        for (auto &f : old) fs::remove(f);
    }

    string mk, names, all, failed, pages, icons, icon_files, icon_list, list = "#include \"scone.h\"\n\nstatic const AppInfo list[] = {\n";
    vector<std::pair<string, string>> python;
    size_t app_count = 0, page_count = 0;
    for (auto &f : fs::directory_iterator("lib"))
        if (f.path().extension() == ".py") python.push_back({f.path().filename().string(), f.path().generic_string()});
    std::sort(python.begin(), python.end());
    for (const App &a : apps) {
        if (!a.python) {                    // how to build it, even if that failed last time
            all += " " + a.id;
            mk += a.id + "_SRC :=";
            for (const string &f : a.sources) mk += " " + f;
            mk += "\n" + a.id + "_FLAGS := " + a.flags + "\n";
            if (!a.files.empty()) {
                vector<std::pair<string, string>> files;
                for (const string &f : a.files) files.push_back({f.substr(5 + a.id.size() + 1), f});     // without "apps/NAME/"
                write("obj/apps/" + a.id + ".S", embed(files));
                mk += a.id + "_OBJ := obj/apps/" + a.id + ".files.o\nobj/apps/" + a.id + ".files.o:";
                for (const string &f : a.files) mk += " " + f;
                mk += "\n";
            }
            if (fs::exists("obj/failed/" + a.id)) {
                failed += " " + a.id;
                left_out.push_back({a.id, reason(read("obj/failed/" + a.id), a.id)});
                continue;
            }
            names += " " + a.id;
        }
        auto yes = [](bool b) { return b ? "true" : "false"; };
        list += "    {" + quote(a.id) + ", " + quote(a.name) + ", " + quote(a.description) + ", " + a.color + ", "
              + quote(a.python ? a.id + "/" + a.main : "") + ", " + yes(a.launcher && !a.hidden) + ", " + yes(a.hidden) + "},\n";
        for (const Page &p : a.pages) {
            pages += "    {&list[" + std::to_string(app_count) + "], " + quote(p.title) + ", " + quote(p.text) + "},\n";
            page_count++;
        }
        int icon = a.icon_size;
        if (icon) {
            string pixels = "obj/icons/" + a.id;
            write(pixels, a.pixels);
            icons += "i" + std::to_string(app_count) + ": .incbin " + quote(pixels) + "\n";
            icon_files += " " + pixels;
        }
        icon_list += ".quad " + std::to_string(icon) + ", " + (icon ? "i" + std::to_string(app_count) : "0") + "\n";
        app_count++;
        if (!a.python) continue;
        for (const string &f : a.sources) python.push_back({f.substr(5), f});
        for (const string &f : a.files) python.push_back({f.substr(5), f});
    }
    mk += "ALL_CPP_APPS :=" + all + "\nFAILED :=" + failed + "\nCPP_APPS :=" + names + "\nPYTHON_FILES :=";
    for (auto &[name, path] : python) mk += " " + path;
    mk += "\nICON_FILES :=" + icon_files;
    // A list can't be empty in C++, so there's always one more at the end that isn't counted.
    list += "    {},\n};\nconst AppList installed_apps = {list, " + std::to_string(app_count) + "};\n"
            "\nstatic const HelpPage pages[] = {\n" + pages + "    {},\n};\nconst HelpList help_pages = {pages, " + std::to_string(page_count) + "};\n";
    std::sort(left_out.begin(), left_out.end());
    string summary;
    list += "\nstatic const LeftOutApp left_out[] = {\n";
    for (auto &[id, why] : left_out) {
        list += "    {" + quote(id) + ", " + quote(why) + "},\n";
        summary += "  " + id + ": " + why + "\n";
    }
    list += "    {},\n};\nconst LeftOutList left_out_apps = {left_out, " + std::to_string(left_out.size()) + "};\n";
    if (!summary.empty()) summary = "\nThese apps have a mistake in them, so they were left out. Everything else was built:\n" + summary + "\n";
    if (!notes.empty()) summary += "Skipped, in user/apps/:\n" + notes;
    write("obj/left_out.txt", summary);
    write("obj/apps.mk", mk + "\n");
    write("obj/apps.cpp", list);
    write("obj/python.S", embed(python));
    // In sections of their own, so only the programs that show icons have them.
    write("obj/icons.S", ".section .rodata.icon_pixels,\"a\"\n.balign 16\n" + icons + ".section .rodata.app_icons,\"a\"\n.balign 8\n"
          ".globl app_icons\napp_icons:\n" + icon_list + ".section .note.GNU-stack,\"\",@progbits\n");
}
