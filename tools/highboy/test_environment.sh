#!/bin/bash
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

test_repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
if test_git_common="$(git -C "$test_repo" rev-parse --path-format=absolute --git-common-dir 2>/dev/null)"; then
  test_project_venv="$test_git_common/highboy-tools/tests"
  if [ -x "$test_project_venv/bin/python3" ]; then
    export VIRTUAL_ENV="$test_project_venv"
    export PATH="$test_project_venv/bin:$PATH"
    unset PYTHONHOME
  fi
fi
unset test_repo test_git_common test_project_venv

if command -v brew >/dev/null 2>&1; then
  for test_formula in libsodium openssl@3; do
    if test_prefix="$(brew --prefix "$test_formula" 2>/dev/null)" && [ -d "$test_prefix/lib/pkgconfig" ]; then
      export PKG_CONFIG_PATH="${PKG_CONFIG_PATH:+$PKG_CONFIG_PATH:}$test_prefix/lib/pkgconfig"
    fi
  done
  unset test_formula test_prefix
fi
