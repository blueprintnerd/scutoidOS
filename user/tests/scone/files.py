from scone import *
save_file("/a.txt", "one\n")
append_file("/a.txt", "two\n")
print(load_file("/a.txt").split("\n"), list_files(), file_exists("/a.txt"), file_exists("/b"))
move_file("/a.txt", "/b")
print(list_files("/"))
delete_file("/b")
for f in (lambda: load_file("/b"), lambda: delete_file("/b"), lambda: make_folder("/x"), lambda: save_file("/n", 5), lambda: load_file(3), lambda: load_file("a\0b")):
    try:
        f()
    except Exception as e:
        print(type(e).__name__, e)
