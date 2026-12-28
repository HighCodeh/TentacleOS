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

"""Validate simulator exports with parsers independent of the firmware writer."""
import csv
import json
from pathlib import Path
import sys

def main():
    root = Path(sys.argv[1])
    sessions = [p for p in root.rglob('wigle.csv') if p.parent.name != 'test-sessions']
    assert sessions, 'No finalized sessions found'
    located = unlocated = alerts = radios = positions = 0
    for path in sessions:
        with path.open(encoding='utf-8', newline='') as stream:
            assert stream.readline().startswith('WigleWifi-1.6,')
            rows = list(csv.reader(stream))
        assert len(rows[0]) == 14
        for row in rows[1:]:
            assert len(row) == 14, row
            assert -90 <= float(row[7]) <= 90 and -180 <= float(row[8]) <= 180
            assert row[10] == '', 'HDOP must not be misrepresented as accuracy in meters'
            assert row[-1] in ('WIFI', 'BLE')
        observations = [json.loads(line) for line in path.with_name('observations.jsonl').read_text(encoding='utf-8').splitlines()]
        located_here = sum(item['position'] is not None and item['source'] in ('wifi','ble') for item in observations)
        assert located_here == len(rows) - 1
        located += located_here
        unlocated += sum(item['position'] is None for item in observations)
        for entry in path.with_name('alerts.jsonl').read_text(encoding='utf-8').splitlines():
            item = json.loads(entry)
            assert item['reason'] and item['confidence'] in (1, 2)
            assert item['located'] == (item['position'] is not None)
            alerts += 1
        radio_path=path.with_name('radios.jsonl')
        if radio_path.exists():
            for line in radio_path.read_text(encoding='utf-8').splitlines():
                item=json.loads(line); assert item['kind'] in ('lora','adsb')
                if item['kind']=='lora':
                    assert 0<len(bytes.fromhex(item['payload_hex']))<=255
                    assert not item['authenticated']
                else:
                    assert item['crc_valid'] and len(item['icao'])==6
                    position=item['aircraft_position']
                    if position is not None:
                        assert -90<=position['lat']<=90 and -180<=position['lon']<=180
                        assert 0<=position['age_ms']<=15000 and position['source']=='airborne_cpr'
                        positions+=1
                if item['receiver'] is not None:
                    assert -90<=item['receiver']['lat']<=90 and -180<=item['receiver']['lon']<=180
                radios+=1
    print(f'PASS: {len(sessions)} sessions; {located} geotagged rows, {unlocated} unlocated observations, {alerts} alert records, {radios} radio records, {positions} aircraft positions')

if __name__ == '__main__':
    main()
