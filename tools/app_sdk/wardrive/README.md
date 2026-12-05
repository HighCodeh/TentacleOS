<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

See [USB GPS wardriving](../../../docs/gps/README.md).

Build with `bash build.sh`; requires firmware ABI 1.26. The app is portrait-only.
Test UI with `clang -std=c11 -fsanitize=undefined -I../../../firmware_p4/components/Service/app_runtime/include test.c -o /tmp/wardview-test`, then `/tmp/wardview-test <existing-output-directory>`. Fixtures are simulated, not hardware results.
