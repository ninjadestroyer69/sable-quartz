# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the PC version: dist\rfpc\rfpc.exe (Release) or dist\rfpc-debug\rfpc.exe (-Config Debug, validation layer on),
# at the repository's root.
#   powershell -File platforms\pc\build_pc.ps1 [-Config Release|Debug] [-Clean] [-Public]
# -Public: Open-rFactor.exe as released, where its sources are; rfpc.exe is the same with or without it.
# Toolchain: zig cc 0.16 (pip package ziglang), CMake 3.25+, Ninja; the Vulkan SDK's headers (VULKAN_SDK, default
# C:\VulkanSDK\1.4.363.1). SDL3, zlib and FFmpeg are fetched by CMake at fixed versions (FFmpeg's configure runs once per
# build folder with Git for Windows' sh, about a minute). Open-rFactor.exe (the installation and the launcher, a closed
# program built only where its sources are, platforms\pc\launcher) also needs Rust: cargo (rustup; found in PATH, else in
# CARGO_HOME\bin) and its toolchain stable-x86_64-pc-windows-gnullvm; without it the rest is built and that program is
# left out, said below. The public repository holds the engine alone: rfpc.exe, without Rust. docs\PORTING_PC.md, "Build".
param(
    [ValidateSet('Release', 'Debug')] [string] $Config = 'Release',
    [switch] $Clean,
    [switch] $Public
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = Split-Path -Parent (Split-Path -Parent $here)

function Need($what, $ok, $hint) {
    if (-not $ok) { throw "$what not found: $hint" }
}

Need 'cmake' (Get-Command cmake -ErrorAction SilentlyContinue) 'install CMake 3.25 or later'
Need 'ninja' (Get-Command ninja -ErrorAction SilentlyContinue) 'pip install ninja'
$zig = & python -c "import ziglang, os; print(os.path.join(os.path.dirname(ziglang.__file__), 'zig.exe'))" 2>$null
Need 'zig' ($zig -and (Test-Path $zig)) 'pip install ziglang==0.16.0'
if (-not $env:VULKAN_SDK) { $env:VULKAN_SDK = 'C:\VulkanSDK\1.4.363.1' }
Need 'the Vulkan SDK' (Test-Path (Join-Path $env:VULKAN_SDK 'Include\vulkan\vulkan.h')) "VULKAN_SDK=$env:VULKAN_SDK"

$build = Join-Path $root ("build\pc\" + $Config.ToLower())
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }
$env:RFPC_ZIG = $zig

# Rust, for Open-rFactor.exe when its sources are here: cargo in PATH, else CARGO_HOME's (rustup's RUSTUP_HOME then
# names its toolchains)
$launcher = Test-Path (Join-Path $here 'launcher\launcher.cmake')
$cargo = $null
if ($launcher) {
    $cargo = (Get-Command cargo -ErrorAction SilentlyContinue).Source
    if (-not $cargo -and $env:CARGO_HOME -and (Test-Path (Join-Path $env:CARGO_HOME 'bin\cargo.exe'))) { $cargo = Join-Path $env:CARGO_HOME 'bin\cargo.exe' }
}
$cargoArg = @()
if ($cargo) { $cargoArg = @("-DORF_CARGO=$cargo") }
elseif ($launcher) { Write-Warning 'Rust not found (cargo): Open-rFactor.exe, the installation and the launcher, will not be built (docs\CONTRIBUTING.md)' }

$publicValue = if ($Public) { 'ON' } else { 'OFF' }
# (ORF_PUBLIC only where the launcher's sources are: the engine alone has no such option)
$publicArg = @()
if ($launcher) { $publicArg = @("-DORF_PUBLIC=$publicValue") }
$cache = Join-Path $build 'CMakeCache.txt'
# (CMake keeps the path with forward slashes: compared so, the next build does not configure again)
$known = (Test-Path $cache) -and (-not $cargo -or (Select-String -Path $cache -SimpleMatch -Quiet ("ORF_CARGO:FILEPATH=" + $cargo.Replace('\', '/'))))
# (-Public or not: the cache's ORF_PUBLIC the same, else configured again)
if ($known -and $launcher) { $known = Select-String -Path $cache -SimpleMatch -Quiet ("ORF_PUBLIC:BOOL=" + $publicValue) }
if (-not (Test-Path (Join-Path $build 'build.ninja')) -or -not $known) {
    & cmake -G Ninja -S $here -B $build "-DCMAKE_TOOLCHAIN_FILE=$here\cmake\zig-toolchain.cmake" "-DCMAKE_BUILD_TYPE=$Config" @cargoArg @publicArg
    if ($LASTEXITCODE -ne 0) { throw 'cmake: the configuration failed' }
}
& cmake --build $build
if ($LASTEXITCODE -ne 0) { throw 'cmake: the build failed' }

$dist = if ($Config -eq 'Debug') { Join-Path $root 'dist\rfpc-debug' } else { Join-Path $root 'dist\rfpc' }
$ini = Join-Path $dist 'rfpc.ini'
if (-not (Test-Path $ini)) {
    # The settings of the PC version, beside the program; every key can also be given on the command line (--Key value).
    @(
        '; Open-rFactor (PC). Each key can also be given on the command line: --Key value (--root, --run for short).',
        '[rfpc]',
        '; The rFactor installation, read only. Empty: the folder above rfpc.exe that holds UIData\UI.OSC (none: rfpc says so and ends).',
        'GameRoot=',
        '; The PC version''s own folder (log.txt, autotest.txt, caches; for the player''s own installation, its copy of UserData: a copy made by the installer uses its own), relative to rfpc.exe.',
        'RunDir=run',
        '; The window. None of these three: the desktop in borderless full screen, at its definition and frequency.',
        '; Width and Height: the surface in pixels (a window, resizable, unless Fullscreen=1). Display: the screen (0 the primary).',
        ';Width=1920',
        ';Height=1080',
        ';Fullscreen=1',
        ';Display=0',
        '; The game''s display keys are read in its Config.ini (WidescreenUI, FSAA, VSync, SubViews, ShaderLevel); a line here',
        '; reads one over, for this program only (Config.ini is never written). VSync=1: FIFO; 0: MAILBOX, else IMMEDIATE.',
        ';WidescreenUI=1',
        ';FSAA=0',
        ';VSync=0',
        ';SubViews=0',
        ';   ShaderLevel: the shaders'' level (1 DX7, 2 DX8, 3 DX9; 0 the card''s own).',
        ';ShaderLevel=3',
        '; Options, off by default: each changes the image or the behaviour of the game (docs\PORTING_PC.md).',
        ';   ExclusiveFullscreen=1: full screen in the display mode closest to Width x Height at Refresh Hz (0: the desktop''s).',
        ';ExclusiveFullscreen=0',
        ';Refresh=0',
        ';   Tearing=1: with VSync=0, IMMEDIATE (tearing) rather than MAILBOX, as the game''s full screen without VSync.',
        ';Tearing=0',
        ';   FovBelow34=1: Vertical FOV Angle of the player file read from 1 degree (the game: 34 to 100).',
        ';FovBelow34=0',
        ';   FullColorUI=1: Low Detail UI of the player file ignored (the interface at full colour).',
        ';FullColorUI=0',
        ';   UseConfigVideoMode=1: the game''s display mode from Config.ini (VideoMode, WindowedMode) in its own list of modes.',
        ';UseConfigVideoMode=0',
        ';   NoFocusPause=1: a session is not paused when the window loses the focus (the rest of the focus''s rule is the game''s).',
        ';NoFocusPause=0',
        ';   ControllerHotPlug=1 (the default): a game controller plugged in while the game runs takes its slot or an empty one at once; 0: the game''s (only at a re-enumeration).',
        ';ControllerHotPlug=1',
        '; The animated pit crew (a function of the port, not of the game: docs\PORTING.md, "Animated pit crew"): the folder of the crew sets',
        '; (one folder per set: crew.ini and its glTF models; never the game''s files), absolute or relative to rfpc.exe. Without',
        '; this key: pitcrew, the pack the build copies beside rfpc.exe (packs\pitcrew, its licences in pitcrew\LICENSE.md).',
        '; Empty: the game''s still crew (STARTBOX.GMT).',
        ';PitCrewDir=pitcrew',
        '; The weather''s sounds (a function of the port: docs\PORTING.md, "Dynamic sky, clouds, weathers and storms"):',
        '; the folder of rain_loop.wav and the thunders, absolute or relative to rfpc.exe. Without this key: weather, the pack the build copies',
        '; beside rfpc.exe (packs\weather, its licence in weather\LICENSE.md). Empty: none.',
        ';WeatherDir=weather',
        '; The mod archives (a function of the port: docs\MODS.md): the .zip and .7z files of the game''s Mods folder turned off,',
        '; their file names with | between them (the launcher''s Mods page writes it); they stay in Mods. ~Mod Archives=0: none read.',
        ';DisabledMods=',
        '; The Khronos validation layer (Vulkan SDK): 1 on (synchronisation checks), 2 with the GPU-assisted checks instead (slow). On (1) by default in the Debug build.',
        ';Validation=1',
        '; A device lost (the driver reset the GPU): 1 a checkpoint before each draw, the ones the GPU reached, the draws in flight and what held a faulting GPU address to log.txt (diagnostic, NVIDIA).',
        ';Checkpoints=0',
        '; A device lost: the GPU bounds its accesses (diagnostic, off as the game): 1 buffers, 2 images, 4 null descriptors, 7 all.',
        ';Robustness=0',
        '; No window and no Vulkan (tests: autotest.txt runs as fast as the machine goes); without QuitAfter the run ends once log.txt passes HeadlessLogLimit MiB (512).',
        'Headless=0',
        '; Tests (an autotest.txt in RunDir): the sound output turned down to this per cent (100: as it is).',
        ';TestVolume=2',
        '; The port''s choices (game/port.h), as the Open-rFactor launcher writes them: ~Name=value is the choice''s value on this',
        '; PC (0: the real game''s); a profile''s rfvita_options.ini keeps the priority. Without a line: the PC''s value of the table.',
        ';~Dynamic Shadows=1'
    ) | Set-Content -Encoding ASCII $ini
}
$exe = Join-Path $dist 'rfpc.exe'
Need 'rfpc.exe' (Test-Path $exe) 'the build did not make it'
Write-Host "OK: $exe"

# The PS Vita's version, when it is built (dist\rfvita.vpk, made by the Vita's build in the working repository): put with
# the PC's files, so that Open-rFactor.exe carries it and its page "PS Vita" prepares the Vita's folder beside the copy.
# Never in the public build (-Public): taken out of dist\rfpc before the packing.
$vpk = Join-Path $root 'dist\rfvita.vpk'
$vpkHere = Join-Path $dist 'rfvita.vpk'
if ($launcher -and -not $Public -and (Test-Path $vpk)) {
    Copy-Item -Force $vpk $vpkHere
    Write-Host ("OK: $vpkHere (the VPK of " + (Get-Item $vpk).LastWriteTime.ToString('yyyy-MM-dd HH:mm') + ')')
} elseif (Test-Path $vpkHere) {
    Remove-Item -Force $vpkHere
}

# Open-rFactor.exe (Release), the one file a player downloads: the program, then the whole of dist\rfpc but rfpc's run
# folder, the debug symbols and the program itself, packed by the program. It carries the port only: its packing
# refuses a file of the game's kind.
$app = Join-Path $dist 'Open-rFactor.exe'
if (-not $launcher) {
    # the engine alone (the public repository): rfpc.exe and its folder, dist\rfpc
} elseif (-not (Test-Path $app)) {
    if ($cargo) { throw 'Open-rFactor.exe: the build did not make it' }
    Write-Warning 'Open-rFactor.exe not built (no Rust): dist\Open-rFactor.exe not made'
} elseif ($Config -eq 'Release') {
    $setup = Join-Path $root 'dist\Open-rFactor.exe'
    & $app --pack $dist $setup | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Open-rFactor.exe could not be packed' }
    Write-Host "OK: $setup"
}
