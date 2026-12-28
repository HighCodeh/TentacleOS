# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

param(
  [ValidateSet('p4','c5','sim')][string]$Target='sim',
  [string]$IdfPath=(Join-Path $env:USERPROFILE 'esp/esp-idf-v6.1'),
  [string]$Tooling=$(if ($env:QM_TOOLING) { $env:QM_TOOLING } else { Join-Path $PSScriptRoot '../.tools' }),
  [string]$CompilerBin=(Join-Path $env:USERPROFILE '.platformio/packages/toolchain-gccmingw32/bin'),
  [string]$CmakePath=(Join-Path $env:USERPROFILE '.espressif/tools/cmake/4.0.3/bin/cmake.exe'),
  [string]$NinjaBin=(Join-Path $env:USERPROFILE '.espressif/tools/ninja/1.12.1'),
  [string]$IdfPython=(Join-Path $env:USERPROFILE '.espressif/python_env/idf6.1_py3.14_env/Scripts/python.exe')
)
$ErrorActionPreference='Stop'
$env:PYTHONUTF8='1'
$projectRoot=Split-Path $PSScriptRoot -Parent
if ($Target -eq 'sim') {
  $compiler=$CompilerBin.Replace('\','/')
  $cmake=$CmakePath
  $env:PATH="$CompilerBin;$NinjaBin;$env:PATH"
  & $cmake -S "$projectRoot/sim" -B "$projectRoot/sim/build" -G Ninja -DCMAKE_BUILD_TYPE=Debug "-DCMAKE_C_COMPILER=$compiler/gcc.exe" "-DCMAKE_CXX_COMPILER=$compiler/g++.exe" "-DQM_LVGL_DIR=$Tooling/lvgl" "-DQM_SDL_DIR=$Tooling/SDL2-2.32.10/i686-w64-mingw32"
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  & $cmake --build "$projectRoot/sim/build" -j 8
  exit $LASTEXITCODE
}
$env:IDF_PATH=$IdfPath
$exports=& $idfPython "$IdfPath/tools/idf_tools.py" export --format key-value
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
foreach ($line in $exports) {
  if ($line -match '^([A-Za-z_][A-Za-z_0-9]*)=(.*)$') {
    $value=$Matches[2].Replace('%PATH%',$env:PATH)
    [Environment]::SetEnvironmentVariable($Matches[1],$value,'Process')
  }
}
$env:IDF_COMPONENT_MANAGER="1"
$firmware=[IO.Path]::GetFullPath("$projectRoot/../firmware_$Target").Replace('\','/')
$sdkRevision=& git -C $IdfPath rev-parse HEAD
$expectedRevision=& git -C $IdfPath rev-parse 'v6.1^{commit}'
if ($LASTEXITCODE -ne 0 -or $sdkRevision -ne $expectedRevision) { throw 'ESP-IDF v6.1 is required' }
& $idfPython "$projectRoot/../tools/highboy/check_contracts.py"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $idfPython "$IdfPath/tools/idf.py" -C $firmware -B "$firmware/build" -D "SDKCONFIG=$firmware/build/sdkconfig" -D "SDKCONFIG_DEFAULTS=$firmware/sdkconfig.defaults" -D HIGH_BOY_USB_VOICE=OFF -D CMAKE_NINJA_FORCE_RESPONSE_FILE=ON build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $idfPython "$projectRoot/../tools/highboy/check_contracts.py" --require-built $Target
exit $LASTEXITCODE
