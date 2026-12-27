#!/usr/bin/env python3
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

"""Generate the app/asset compatibility contract used by the guarded updater."""
import argparse
import hashlib
from pathlib import Path


def _add_file(contract, label, path):
    data = path.read_bytes()
    label_bytes = label.encode('utf-8')
    contract.update(len(label_bytes).to_bytes(8, 'big'))
    contract.update(label_bytes)
    contract.update(len(data).to_bytes(8, 'big'))
    contract.update(hashlib.sha256(data).digest())


def calculate_contract(root, extras=()):
    """Return a deterministic digest for the source files that make assets."""
    root = Path(root).resolve()
    contract = hashlib.sha256()
    for path in sorted(root.rglob('*')):
        if not path.is_file() or path.name == '.DS_Store':
            continue
        _add_file(contract, path.relative_to(root).as_posix(), path)
    for path in sorted(Path(extra).resolve() for extra in extras):
        if path.is_file():
            _add_file(contract, f'extra/{path.name}', path)
    return contract.hexdigest()


def write_header(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        '''/* Copyright (c) 2025 HIGH CODE LLC
 *
 * TentacleOS is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * TentacleOS is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef HIGHBOY_ASSETS_CONTRACT_H
#define HIGHBOY_ASSETS_CONTRACT_H

#define HIGHBOY_ASSETS_CONTRACT "'''
        + value
        + '''"

#endif
''')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--header', required=True, type=Path)
    parser.add_argument('--extra', action='append', default=[], type=Path)
    args = parser.parse_args()
    write_header(args.header, calculate_contract(args.root, args.extra))


if __name__ == '__main__':
    main()
