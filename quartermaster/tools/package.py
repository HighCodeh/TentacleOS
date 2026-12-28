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

"""Package the stock app candidates and complete tracked source; never flash."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parent
BASE = '8e530dc99e48c88372d477961d87b8b71d7eb998'


def copy(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--tooling', type=Path, required=True)
    parser.add_argument('--compiler', type=Path, required=True)
    parser.add_argument('--idf', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.exists() and any(output.iterdir()):
        raise SystemExit('Use a new empty output directory; existing bundles are preserved.')
    if subprocess.check_output(['git', 'diff', 'HEAD', '--name-only'], cwd=REPO).strip():
        raise SystemExit('Commit reviewed tracked source before packaging.')
    commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=REPO, text=True).strip()
    output.mkdir(parents=True, exist_ok=True)
    for name in ('quartermaster_highboy_sim.exe', 'SDL2.dll'):
        copy(ROOT/'sim/build'/name, output/'simulator'/name)
    tests = ('core', 'alert_reference', 'radio', 'ui', 'stock_service', 'stock_ui', 'stock_host', 'credentials', 'home_ui', 'upload', 'upload_http', 'upload_worker', 'stock_radio', 'node', 'node_worker', 'node_radio', 'console')
    for name in tests:
        copy(ROOT/'sim/build'/f'qm_{name}_tests.exe', output/'verification'/f'qm_{name}_tests.exe')
    targets = {}
    for chip in ('p4', 'c5'):
        project = REPO/f'firmware_{chip}'
        build = project/'build'
        binary = f'TentacleOS_{chip.upper()}.bin'
        evidence = json.loads((build/'build-evidence.json').read_text())
        if evidence['sha256'] != digest(build/binary) or evidence['hardware_validated']:
            raise SystemExit('Build evidence does not describe this development binary.')
        targets[chip] = {'application': binary, 'bytes': (build/binary).stat().st_size,
                        'sha256': digest(build/binary), 'memory': evidence['memory']}
        for name in (binary, f'TentacleOS_{chip.upper()}.elf', 'assets.bin',
                     'bootloader/bootloader.bin', 'partition_table/partition-table.bin',
                     'ota_data_initial.bin', 'flash_args', 'flasher_args.json',
                     'sdkconfig', 'build-evidence.json'):
            copy(build/name, output/'firmware'/chip/name)
        copy(project/'dependencies.lock', output/'firmware'/chip/'dependencies.lock')
    copy(ROOT/'stock-tests.log', output/'verification/native-tests.log')
    for name in ('stock-web-tests.log', 'stock-exports.log'):
        copy(ROOT/name, output/'verification'/name)
    for name in ('VALIDATION.md', 'UPSTREAM.md', 'CONSOLE.md', 'ALERTS.md', 'THIRD_PARTY.md', 'ADSB.md', 'THEMES-NODES.md', 'DRAGON-DETECTOR-LICENSE.txt', 'DRAGON-DETECTOR-LICENSE.txt.license'):
        copy(ROOT/'docs'/name, output/'documentation'/name)
    copy(REPO/'docs/quartermaster/README.md', output/'documentation/app-guide.md')
    copy(REPO/'docs/host_link/quartermaster-commands.md', output/'documentation/companion-contract.md')
    for path in (ROOT/'docs/screenshots').glob('*.png'):
        copy(path, output/'screenshots'/path.name)
    copy(ROOT/'assets/quartermaster.conf.example', output/'quartermaster.conf.example')
    for path in (ROOT/'assets').rglob('*'):
        if path.is_file():
            copy(path, output/'artwork'/path.relative_to(ROOT/'assets'))
    copy(REPO/'LICENSE', output/'licenses/TentacleOS-GPL.txt')
    copy(args.tooling/'lvgl/LICENCE.txt', output/'licenses/LVGL-MIT.txt')
    copy(args.tooling/'SDL2-2.32.10/LICENSE.txt', output/'licenses/SDL2-zlib.txt')
    copy(args.idf/'LICENSE', output/'licenses/ESP-IDF.txt')
    for name in ('gcc', 'mingw-w64', 'winpthreads'):
        for path in (args.compiler/'licenses'/name).rglob('*'):
            if path.is_file():
                copy(path, output/'licenses/runtime'/name/path.relative_to(args.compiler/'licenses'/name))
    ported = REPO/'firmware_p4/components/Core/qm_classifier/ported'
    for name in ('LICENSE', 'UPSTREAM_CREDITS.md', 'firmware-notices.txt'):
        copy(ported/name, output/'licenses/classifier'/name)
    for chip in ('p4','c5'):
        managed = REPO/f'firmware_{chip}/managed_components'
        for path in managed.rglob('*'):
            if path.is_file() and path.name.lower().startswith(('license','licence','copying','notice')) and '.git' not in path.parts:
                copy(path, output/'licenses/managed'/chip/path.relative_to(managed))
    subprocess.run(['git','archive','--format=zip','--output='+str(output/'quartermaster-highboy-source.zip'),commit],cwd=REPO,check=True)
    rtl = REPO/'firmware_p4/managed_components/esp_rtl_sdr'
    with zipfile.ZipFile(output/'rtl-sdr-managed-source.zip','w',zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(rtl.rglob('*')):
            if path.is_file() and '.git' not in path.relative_to(rtl).parts:
                archive.write(path,path.relative_to(rtl).as_posix())
    notice=(REPO/'firmware_p4/components/Drivers/pins/board_pins.c').read_text(encoding='utf-8').split('#include',1)[0].strip()
    shell_notice='\n'.join('#'+line[2:] if line.startswith('//') else line for line in notice.splitlines())
    cmd_notice='\n'.join('rem'+line[2:] if line.startswith('//') else line for line in notice.splitlines())
    (output/'launch-simulator.ps1').write_text(shell_notice+"\n\n$ErrorActionPreference='Stop'\n$location=Join-Path $PSScriptRoot 'simulator'\nStart-Process -FilePath (Join-Path $location 'quartermaster_highboy_sim.exe') -ArgumentList '--stock' -WorkingDirectory $location -WindowStyle Normal\n",encoding='utf-8')
    (output/'Start Quartermaster Simulator.cmd').write_text('@echo off\n'+cmd_notice+'\npowershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%~dp0launch-simulator.ps1"\n',encoding='utf-8')
    launch=(output/'launch-simulator.ps1').read_text(encoding='utf-8')
    (output/'launch-console.ps1').write_text(launch.replace("-ArgumentList '--stock'", "-ArgumentList '--stock --console'"),encoding='utf-8')
    launcher=(output/'Start Quartermaster Simulator.cmd').read_text(encoding='utf-8')
    (output/'Start Quartermaster Console.cmd').write_text(launcher.replace('launch-simulator.ps1','launch-console.ps1'),encoding='utf-8')
    markdown_notice=(ROOT/'README.md').read_text(encoding='utf-8').split('-->',1)[0]+'-->\n\n'
    (output/'README.md').write_text(markdown_notice+f"""# Quartermaster Highboy — stock app preview

Source commit: `{commit}`. Official dev base: `{BASE}`.

Open **Start Quartermaster Simulator.cmd** for the eight-selection home menu.
Open **Start Quartermaster Console.cmd** for the same app with an interactive
terminal. Type `quartermaster help` for controls. Console-owned recording and
alerts continue through menu navigation; use `quartermaster stop` to save.
See documentation/CONSOLE.md for commands, ownership and synthetic test limits.
Arrows select; Enter opens. Open Wardrive and press Enter to start. Escape returns
Home while recording/alerts continue. G toggles GPS outside the key editor;
closing saves. Settings → Keys accepts synthetic values for this run only:
type/paste, Backspace, Ctrl+Enter saves, Escape cancels. Save a drive, start a new
one, then use Logs to select and upload the completed CSV. Desktop uploads are
simulated: F1 success, F2 rejected keys, F3 rate limit, F4 no network, F5 invalid
reply. Enter twice confirms; Escape returns to Logs without cancelling. Enter
during upload cancels it. Actual firmware uploads use the keys in Settings and
an existing Wi-Fi station connection; live provider acceptance is unverified.
Radio opens separate LoRa and RTL-SDR cards. Enter starts/stops. LoRa Up changes
the idle preset; Down browses packet history. SDR Up opens its controls: Up/Down
select Mode, Frequency, Tuning step or Requested gain; Enter changes it. On
Frequency, Left/Right tunes and Enter selects the next preset. Stop only SDR to
edit. Back returns to the receiver. During ADS-B, Down pages aircraft with
fresh latitude/longitude, barometric altitude and position age. Escape returns to Radio/Home and keeps capture,
alerts and receivers running. F6 simulates USB disconnection; F7 a LoRa error.
Enter retries. Radio input and uploads are synthetic on the desktop; the simulator
never scans the computer's radios.

Firmware is the normal **TentacleOS_P4 / TentacleOS_C5** pair. Quartermaster
opens from **Apps → Quartermaster**. These files are hardware-unverified build
candidates, not an instruction to write fixed offsets on an unidentified unit.
No device was flashed. Use the source archive's guarded stock deployment tools
after checking the delivered board, installed partition layout and backups.
The P4 boot animation requires the matching **assets.bin**; app-only updates do
not install it. Stock charging/power management is retained.

`manifest.json` hashes the package and identifies both applications. Each target
includes static memory/compiler evidence, effective sdkconfig and dependency
lockfile. The complete tracked source is in `quartermaster-highboy-source.zip`;
the managed RTL-SDR dependency source and licenses are included separately.
Build dependencies remain pinned in the component manifests/lockfiles.

Read documentation/VALIDATION.md for evidence and hardware acceptance. Relative
source documentation links resolve after extracting the complete source archive.
The stock app includes receive-only SX1262 LoRa, RTL2832U/R820T2 spectrum and
1090 MHz DF17 ADS-B, with shared drive logging. Receiver ownership, guarded USB
power and stop/disconnect cleanup are implemented; actual RF reception and
sustained coexistence still require the Highboy. USB Companion and USB SDR cannot
share the same port. Use native controls for both C5 survey receivers plus SDR.
Settings includes Follow system, Dark, Light, BWM and WDGWars. Node includes
the original JCMK and Biscuit Shop logos. Native JCMK node mode reserves the C5
and requires stopping the local drive; its simulator counterpart is synthetic.
Biscuit Ultra/Pro Wi-Fi node mode uses the Dragon-Detector plain-text protocol.
Encrypted sessions and BLE roles are unsupported; actual Ultra/Pro testing is
still required. In the simulator, start/pair a Biscuit node, then F8 toggles its
synthetic manager's wardrive; F9 releases it and F10 toggles the unsupported
encrypted advertisement. Read documentation/THEMES-NODES.md for exact limits.
External Companion client UI and real Web/BLE/USB acceptance also remain open.
""",encoding='utf-8')
    for path in (output/'manifest.json',output/'quartermaster-highboy-source.zip',output/'rtl-sdr-managed-source.zip'):
        Path(str(path)+'.license').write_text(notice+'\n',encoding='utf-8')
    hashes={p.relative_to(output).as_posix():digest(p) for p in sorted(output.rglob('*')) if p.is_file()}
    manifest={'status':'stock-app-hardware-unverified-development-candidate','source_commit':commit,
              'upstream_dev':BASE,'spi_protocol_version':2,'idf':'6.1','targets':targets,
              'files_sha256':hashes}
    (output/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
    print(f'Packaged {len(hashes)} files from {commit} into {output}')


if __name__=='__main__':
    main()
