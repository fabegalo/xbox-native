$ErrorActionPreference = 'Stop'
function Invoke-Checked([scriptblock]$Action) {
    & $Action
    if ($LASTEXITCODE) { throw "Command failed ($LASTEXITCODE): $Action" }
}
$vs = (& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -version '[17.0,18.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
if (!$vs) { throw 'Visual Studio 2022 required on the build machine' }
Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
$dest = Join-Path $PWD '.local/distribution'
function Get-LockedFile($Url, $Name, $Digest) {
    Invoke-Checked { curl.exe -fL --retry 3 -o $Name $Url }
    if ((Get-FileHash $Name).Hash -ne $Digest) { throw "Incorrect archive digest: $Name" }
}
$tools = Join-Path $PWD '.local/toolchains'
$llvm = Join-Path $tools 'llvm-23.1.7'
$ninja = Join-Path $tools 'ninja-1.13.2'
New-Item -ItemType Directory -Force $llvm,$ninja | Out-Null
Get-LockedFile 'https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip' "$tools/ninja.zip" '07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65'
Expand-Archive "$tools/ninja.zip" -DestinationPath $ninja
Get-LockedFile 'https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.7/clang%2Bllvm-23.1.7-x86_64-pc-windows-msvc.tar.xz' "$tools/clang.tar.xz" '3e54d03209f260e806a303304766ce1c8451b931f846fbfb94938416c632eac0'
Invoke-Checked { 7z x "$tools/clang.tar.xz" "-o$tools" -y }
Invoke-Checked { tar.exe -xf "$tools/clang.tar" --strip-components=1 -C $llvm }
Get-LockedFile 'https://github.com/Kitware/CMake/releases/download/v3.31.12/cmake-3.31.12-windows-x86_64.zip' "$tools/cmake.zip" '0c4baa40f28b3f8225eb3fdf6946c987b4fe901403b4eaf2fbbd9378100aaa0c'
Expand-Archive "$tools/cmake.zip" -DestinationPath $tools
$env:PATH="$tools/cmake-3.31.12-windows-x86_64/bin;$llvm/bin;$ninja;$env:PATH"
$qt = python .github/release/qt.py kit
if ($LASTEXITCODE -or !$qt) { throw 'Qt kit missing' }
Invoke-Checked { cmake --preset win-amd64 "-DNATIVE_VERSION=$env:PROJECT_VERSION" -DXBOX_LAUNCHER=ON "-DCMAKE_PREFIX_PATH=$qt" }
Invoke-Checked { cmake --build --preset win-amd64 --parallel 3 }
Invoke-Checked { ctest --preset win-amd64 --no-tests=error }
Invoke-Checked { cmake --install .local/build/win-amd64 --config Release --prefix .local/install }
Move-Item -LiteralPath .local/install/bin -Destination $dest
# Install the redistributable release CRT from the same compiler installation.
$runtime = Join-Path $env:VCToolsRedistDir 'x64/Microsoft.VC143.CRT'
if (!(Test-Path "$runtime/msvcp140.dll")) { throw 'Redistributable CRT missing' }
Copy-Item "$runtime/*.dll" -Destination $dest
Invoke-Checked { python .github/release/qt.py licenses "$dest/tools/licenses/Qt" }
Copy-Item LICENSE,README.md,README.pt-BR.md -Destination $dest -Force
