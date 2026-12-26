# Builds scone in WSL and boots it in QEMU.
#   .\run.ps1          build and run
#   .\run.ps1 -NoBuild just run
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$qemu = Join-Path $env:ProgramFiles 'qemu'

if (-not $NoBuild) {
    wsl --cd $PSScriptRoot -e make --no-print-directory -s -j8 esp
    if ($LASTEXITCODE) { throw 'The build failed.' }
}

# The kernel's terminal also appears in this window, over the serial port.
Push-Location $PSScriptRoot
try {
    & "$qemu\qemu-system-x86_64.exe" -M q35 -m 512M `
        -drive "if=pflash,unit=0,format=raw,readonly=on,file=$qemu\share\edk2-x86_64-code.fd" `
        -drive 'format=raw,file=fat:rw:esp' `
        -drive 'format=raw,file=disk.img' `
        -rtc base=localtime `
        -serial stdio
} finally { Pop-Location }
