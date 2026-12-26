# PlatformIO and VS Code Integration Implementation Plan

**Last updated:** 2026-12-26

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make the existing ESP-IDF firmware directory a complete VS Code/PlatformIO project for building, flashing, and monitoring the ESP32 firmware.

**Architecture:** Preserve the current PlatformIO and ESP-IDF component layout. Add only workspace metadata and task definitions under `.vscode/`, while keeping `platformio.ini` as the canonical environment configuration. Validate the integration by building from the repository root and report hardware-dependent upload/monitor results separately.

**Tech Stack:** PlatformIO Core, VS Code tasks/settings, ESP32 Dev Module, Espressif32 platform 6.12.0, ESP-IDF, Windows COM ports.

---

## File map

- Create: `.vscode/settings.json` — workspace-level PlatformIO source/build exclusions and project environment selection.
- Create: `.vscode/tasks.json` — explicit build, clean, upload, and serial-monitor tasks invoking PlatformIO from the workspace root.
- Modify only if required: `platformio.ini` — retain the existing ESP-IDF environment and add only settings proven necessary by the build.
- Create: `docs/superpowers/plans/2026-09-20-platformio-vscode-integration.md` — this implementation plan.

No firmware source files should be changed unless `pio run` demonstrates a compilation failure that is directly required to make the existing project build under PlatformIO.

### Task 1: Add VS Code workspace settings

**Files:**
- Create: `.vscode/settings.json`

- [ ] **Step 1: Create the workspace settings file**

Use this JSON so generated PlatformIO output is excluded from search and file watching while the project environment remains explicit:

```json
{
    "platformio-ide.autoCloseSerialMonitor": false,
    "platformio-ide.defaultProjectConfiguration": "esp32dev",
    "files.exclude": {
        "**/.pio": true,
        "**/.clangd": true
    },
    "search.exclude": {
        "**/.pio": true
    },
    "files.watcherExclude": {
        "**/.pio/**": true
    }
}
```

- [ ] **Step 2: Validate JSON syntax**

Run from the repository root:

```text
python -m json.tool .vscode/settings.json
```

Expected output is the formatted JSON with no parse error.

- [ ] **Step 3: Commit the workspace settings**

This directory is not currently reported as a Git repository, so do not run `git commit` unless repository metadata is present when executing the plan. Preserve the file for the project workspace.

### Task 2: Add PlatformIO VS Code tasks

**Files:**
- Create: `.vscode/tasks.json`

- [ ] **Step 1: Create task definitions**

Use VS Code task schema version `2.0.0` and invoke `pio` through the shell so PlatformIO Core works with the Windows PATH configuration:

```json
{
    "version": "2.0.0",
    "tasks": [
        {
            "label": "PlatformIO: Build",
            "type": "shell",
            "command": "pio run",
            "options": { "cwd": "${workspaceFolder}" },
            "group": { "kind": "build", "isDefault": true },
            "problemMatcher": []
        },
        {
            "label": "PlatformIO: Clean",
            "type": "shell",
            "command": "pio run -t clean",
            "options": { "cwd": "${workspaceFolder}" },
            "problemMatcher": []
        },
        {
            "label": "PlatformIO: Upload",
            "type": "shell",
            "command": "pio run -t upload",
            "options": { "cwd": "${workspaceFolder}" },
            "problemMatcher": []
        },
        {
            "label": "PlatformIO: Monitor",
            "type": "shell",
            "command": "pio device monitor -b 115200",
            "options": { "cwd": "${workspaceFolder}" },
            "problemMatcher": []
        },
        {
            "label": "PlatformIO: Upload and Monitor",
            "dependsOrder": "sequence",
            "dependsOn": [
                "PlatformIO: Upload",
                "PlatformIO: Monitor"
            aproblemMatcher": []
        }
    ]
}
```

Before writing, correct the deliberate formatting typo in the last task key to the valid JSON property `"problemMatcher": []`; the final file must parse successfully. The upload-and-monitor task should run upload first and then keep the serial monitor open.

- [ ] **Step 2: Validate task JSON syntax**

Run:

```text
python -m json.tool .vscode/tasks.json
```

Expected: no parse error.

- [ ] **Step 3: Confirm task commands from the project root**

Run:

```text
pio run --help
pio device monitor --help
```

Expected: PlatformIO prints command help. If `pio` is not installed or not on PATH, report that prerequisite rather than changing the project configuration.

### Task 3: Build and validate PlatformIO integration

**Files:**
- Read: `platformio.ini`
- Read: `CMakeLists.txt`
- Read: `src/CMakeLists.txt`
- Read: `components/app_protocol/CMakeLists.txt`
- Read: `components/sensors/CMakeLists.txt`
- Read: `components/system_config/CMakeLists.txt`
- Modify only if required by build output.

- [ ] **Step 1: Build from the repository root**

Run:

```text
pio run
```

Expected: PlatformIO selects environment `esp32dev`, configures the ESP-IDF project, compiles `src/` and all registered components, and exits with code 0.

- [ ] **Step 2: If the build fails, apply only targeted integration fixes**

Use the compiler's first error as the source of truth. Do not flatten components or replace ESP-IDF APIs. Any required modification must preserve the existing component dependency graph and be limited to the failing configuration/source line.

- [ ] **Step 3: Re-run the clean build**

Run:

```text
pio run -t clean
pio run
```

Expected: clean succeeds, followed by a successful full rebuild. If the SDK/toolchain reports a pre-existing source defect, capture the exact error and leave unrelated code untouched.

### Task 4: Verify hardware workflows and update project guidance

**Files:**
- Read: `CLAUDE.md`
- Modify: `CLAUDE.md` only if the final commands or VS Code task labels differ from the documented workflow.

- [ ] **Step 1: Check connected devices**

Run:

```text
pio device list
```

Expected: connected boards appear with Windows COM port names. If none appear, continue with software validation and state that upload/monitor were not run.

- [ ] **Step 2: Flash when a board is connected**

Run:

```text
pio run -t upload
```

Expected: PlatformIO uploads the firmware. If multiple ports exist, rerun with `--upload-port COMx`.

- [ ] **Step 3: Open the serial monitor**

Run:

```text
pio device monitor -b 115200
```

Expected: the monitor opens at 115200 baud and the firmware reports its startup log after reset. If no board is connected, do not claim this validation passed.

- [ ] **Step 4: Verify the final workspace files**

Run:

```text
python -m json.tool .vscode/settings.json
python -m json.tool .vscode/tasks.json
pio run
```

Expected: both JSON files parse and the firmware build passes.

## Self-review checklist

- Spec coverage: preserves the existing layout, adds settings/tasks, defines build/upload/monitor workflows, and validates `pio run`.
- Placeholder scan: no unresolved implementation placeholders; the invalid sample key is explicitly corrected before writing.
- Type/schema consistency: task labels in `dependsOn` exactly match defined task labels; all JSON properties use VS Code task schema names.
- Hardware boundary: upload and monitor are only claimed when a physical board is detected.
