---
name: tentacleos-storage
description: Implement or review TentacleOS configuration and file persistence, storage ownership, bounded I/O and diagnostic feedback. Use for save/load, migration, mount/unmount or storage error handling.
---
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

# TentacleOS storage and diagnostic feedback

Read [Storage API](../../../docs/storage_api/README.md),
[VFS](../../../docs/storage_vfs/README.md) and the affected subsystem's persisted
format. Read [FatFS](../../../docs/fatfs/README.md) only when changing that
integration. Use existing checked writers and configuration workers.

Trace the affected reader/writer, its completion status and existing registered
tests before adding persistence code. Extend the shared implementation and its
failure fixtures; a new screen or Companion consumer should not introduce its
own save worker, mount owner or retry policy for an existing configuration.

## Preserve data and truthful state

Distinguish a missing optional file/key from malformed data, missing media,
allocation failure and I/O errors. Do not overwrite unreadable configuration with
defaults or format a filesystem because mounting failed. Keep migrations
versioned and compatibility explicit.

Validate path roots, filename/UTF-8 byte limits, sizes, offsets and arithmetic
before I/O. Bound serialization and directory/result retention. Copy mutable
configuration into an owned snapshot; serialize concurrent writers through the
existing service rather than writing globals from callbacks.

Publish a saved setting only after checked completion. Account for short writes,
flush/sync and close errors, rename/replacement failure and rollback. Use the
existing atomic replacement mechanism where supported; verify its failure
behavior instead of assuming every filesystem has identical durability.
Document what interruption can leave behind and how the next boot recovers it.

Storage access must respect mount, USB sharing and outstanding-I/O ownership.
Drain or reject conflicting operations before unmount/eject. Release partial
allocations and temporary handles; preserve resources still needed by cleanup.

## Make failures understandable

Use the existing logging and event-feedback contract: identify operation, stage,
owner/request and error, with bounded output and deduplicated recurring events.
Keep high-rate work from flooding the console or holding the notification LED
on. Dispatch user-event LED feedback from task context; respect existing
background-event exceptions. Show progress/result/error in the interface and
report save success only after the checked writer completes.

## Validate persistence

Exercise empty/full/missing media, malformed input, allocation failure, short
read/write, flush/close failure, interrupted replacement, overlapping writes,
restart/reload and cleanup retry. Assert that a failed save does not change the
confirmed setting or claim success. Use explicit filesystem fakes for offline
failure injection and distinguish those results from physical power-loss
durability. Register cases through [testing](../tentacleos-testing/SKILL.md).
