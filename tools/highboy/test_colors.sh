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

test_print() {
  local kind="$1"
  shift
  local color=''
  if [ -t 1 ] && [ "${TERM:-dumb}" != dumb ] && [ -z "${NO_COLOR:-}" ]; then
    case "$kind" in
      pass) color='32' ;;
      fail) color='31' ;;
      warn) color='33' ;;
      info) color='36' ;;
    esac
  fi
  if [ -n "$color" ]; then printf '\033[%sm' "$color"; fi
  printf "$@"
  if [ -n "$color" ]; then printf '\033[0m'; fi
}
