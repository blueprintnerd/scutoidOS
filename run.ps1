# Builds scone in WSL and boots it in QEMU.
#   .\run.ps1          build and run (this also makes scone.iso)
#   .\run.ps1 -NoBuild just run
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$qemu = Join-Path $env:ProgramFiles 'qemu'

if (-not $NoBuild) {
    wsl --cd $PSScriptRoot -e make --no-print-directory -s -j8 iso
    if ($LASTEXITCODE) { throw 'The build failed.' }
}

# QEMU opens its window small and then grows it, which can leave the bottom off the screen.
# This puts it back in the middle each time its size changes while scone starts.
$centre = [PowerShell]::Create().AddScript({
    param($started)
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -Namespace Scone -Name Win -MemberDefinition @'
        public struct Rect { public int Left, Top, Right, Bottom; }
        [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Rect r);
        [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int w, int h, uint flags);
'@
    $last = ''
    while ((Get-Date) -lt $started.AddSeconds(20)) {
        Start-Sleep -Milliseconds 50
        $window = Get-Process qemu-system-x86_64 -ErrorAction SilentlyContinue |
            Where-Object { $_.StartTime -ge $started -and $_.MainWindowHandle -ne 0 } | Select-Object -First 1
        if (-not $window) { continue }
        $r = New-Object Scone.Win+Rect
        if (-not [Scone.Win]::GetWindowRect($window.MainWindowHandle, [ref]$r)) { continue }
        $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
        if ("$w $h" -eq $last) { continue }
        $last = "$w $h"
        $area = [System.Windows.Forms.Screen]::FromHandle($window.MainWindowHandle).WorkingArea
        if ($w -gt $area.Width -or $h -gt $area.Height) { continue }
        $x = $area.X + [int](($area.Width - $w) / 2); $y = $area.Y + [int](($area.Height - $h) / 2)
        $null = [Scone.Win]::SetWindowPos($window.MainWindowHandle, [IntPtr]::Zero, $x, $y, 0, 0, 0x15)   # only move it
    }
}).AddArgument((Get-Date))

# The kernel's terminal also appears in this window, over the serial port.
# whpx runs scone directly on the processor, which is many times faster. If Windows doesn't have
# "Windows Hypervisor Platform" turned on, QEMU says so and carries on without.
# sdl is the kind of window that keeps the mouse inside once you click it. Ctrl+Alt+G lets it out.
# The setting makes one click enough, even when another window was in front.
$env:SDL_MOUSE_FOCUS_CLICKTHROUGH = '1'
Push-Location $PSScriptRoot
try {
    $null = $centre.BeginInvoke()
    & "$qemu\qemu-system-x86_64.exe" -M q35 -m 256M -accel whpx -accel tcg `
        -drive "if=pflash,unit=0,format=raw,readonly=on,file=$qemu\share\edk2-x86_64-code.fd" `
        -drive 'format=raw,file=fat:rw:esp' `
        -drive 'format=raw,file=disk.img' `
        -rtc base=localtime `
        -display sdl `
        -serial stdio
} finally { $centre.Stop(); $centre.Dispose(); Pop-Location }
