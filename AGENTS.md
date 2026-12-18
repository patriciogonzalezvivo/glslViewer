# glslViewer — notes for coding agents

glslViewer is a console-driven OpenGL/WebGL sandbox for GLSL shaders, 2D and 3D. It builds on [VERA](deps/vera), with VERA as a git submodule in `deps/vera`; see [deps/vera/AGENTS.md](deps/vera/AGENTS.md) for the framework API and the command and MCP layers.

There are two kinds of agent work here:
1. **Developing glslViewer:** see [Code map](#code-map) and [Conventions](#conventions).
2. **Using glslViewer as a tool** (live shader editing, introspection, control): see [Agentic integration (MCP)](#agentic-integration-mcp) and the skill [`.github/skills/glslviewer/SKILL.md`](.github/skills/glslviewer/SKILL.md).

## Build

```bash
git submodule update --init --recursive
cmake -B build && cmake --build build -j8          # → build/glslViewer and build/vera-mcp (`make install` installs both)
source <emsdk>/emsdk_env.sh && emcmake cmake -B build_wasm && cmake --build build_wasm -j8   # WASM
```

Quick checks:
- `./build/glslViewer examples/test_100.frag -E screenshot,/tmp/out.png --headless` renders one frame and exits.
- `./build/glslViewer --help` prints the arguments and commands.

## Code map

| Path | What |
|---|---|
| `src/main.cpp` | Argument parsing (two passes), the console (ncurses) and OSC threads, `commandsExecute()`, WASM exports (`command`, `query`, `setFrag`, …), and `mcpInit()` (MCP tools and resources). |
| `src/core/glslViewer.{h,cpp}` | `GlslViewer` sandbox: shader loading/reloading, render passes (buffers, double buffers, postprocessing, …), `commandsInit()`. Also `shaderErrors()` and `shaderErrorsToString()` (the `errors` command and `get_shader_errors`). |
| `src/core/sceneRender.*` | 3D scene: models, lights, shadows, floor, cubemaps. |
| `src/core/uniforms.*` | Uniforms, textures, streams, cameras, and their commands. |
| `src/core/tools/` | Helpers (files, text, record, …). |
| `src/python/` | Python module (pybind11). |
| `deps/vera` | The framework (submodule). Changes there must also be mirrored to other VERA apps (for example Astros' `deps/vera`). |

Docs:
- [ARGUMENTS.md](ARGUMENTS.md): CLI flags.
- [COMMANDS.md](COMMANDS.md): every console command.
- [UNIFORMS.md](UNIFORMS.md): built-in uniforms.
- [DEFINES.md](DEFINES.md): built-in defines.

## Conventions

- C++14, 4-space indent, and the existing style of each file. Keep comments minimal.
- **Every feature is a command first.** Add it to a `CommandList` (`Command(trigger, fn, formula, description, mutex, flags)`) and it reaches the console, `-e`, OSC, WASM, and MCP (`run_command`) at once. Document new commands in [COMMANDS.md](COMMANDS.md).
- A command with no arguments prints its current value; with arguments it sets it. Print results to `std::cout` and problems to `std::cerr`, and return `false` on bad arguments.
- Commands run under `commandsMutex` from any thread, but GL work must be deferred to the render thread (see how `screenshot` and `reload` flag work for the loop).
- Native-only code goes inside `#if !defined(__EMSCRIPTEN__)`. Always check that the WASM build still compiles.

---

## Agentic integration (MCP)

glslViewer exposes everything to AI agents through the [Model Context Protocol](https://modelcontextprotocol.io). The goal is **agentic introspection and control**: an agent can open shaders, read what's on screen (shader errors, uniforms, passes, textures, camera, lights, models), change any of it, and look at the result.

### Ways to connect

| Mode | Command | When |
|---|---|---|
| **Broker (recommended)** | `glslViewer --mcp-broker`, or `vera-mcp` for every VERA app | Register **once** in the agent harness. The agent can then list, launch (as many instances as needed), drive, and close glslViewer windows, including ones the user opened with `--mcp-listen`. |
| Listen | `glslViewer shader.frag --mcp-listen` | The user's own session (console still works) becomes reachable through the broker. |
| Direct stdio | `glslViewer shader.frag --mcp` | The agent harness spawns one dedicated instance (dies with the MCP connection). |

Registration examples for Copilot CLI:

```bash
copilot mcp add glslviewer -- /abs/path/glslViewer/build/glslViewer --mcp-broker
# or one broker for all VERA apps (glslViewer, Astros, …):
copilot mcp add vera -- /abs/path/glslViewer/build/vera-mcp
```

Instances are told apart by a unique **instance id** (`glslViewer-4f3a9c`; override it with `--mcp-id`). Instances advertise themselves in `~/.vera/mcp` (override with `$VERA_MCP_DIR`). Launched instances log to `~/.vera/mcp/<id>.log`.

### Broker tools

| Tool | Purpose |
|---|---|
| `list_instances` | Running instances (id, pid, cwd, loaded files, window) and launchable apps. |
| `launch` | `{app: "glslViewer", args: ["/abs/shader.frag", "/abs/model.ply", …], cwd?}` opens a new window and returns its id. |
| `list_tools` | Tools of an instance (below). |
| `call_tool` | `{instance, tool, arguments}`. Text, images and structured content pass through as-is. |
| `read_resource` | `{instance, uri?}`. Without `uri` it lists the resources. |
| `close_instance` | Quits an instance. |

`instance` can be omitted when only one instance runs.

### Instance tools

| Tool | Purpose |
|---|---|
| `instance_info` | Id, version, pid, cwd, loaded files (path + type), window size, OSC port. |
| `run_command` | Any [console command](COMMANDS.md), several separated by new lines (or as a `commands` array). It returns what they printed, plus errors. |
| `list_commands`, `help` | Discover commands and their usage. |
| `get_shader_errors` | Compilation state of every shader (main, buffers, passes, models…) with errors and warnings **mapped to the original file and line** (through `#include`s). `wait_for_compile: true` waits for the next compilation, for example right after editing a file. |
| `set_shader` | Replace the fragment or vertex source in memory without touching files. Relative `#include`s resolve from the loaded file's folder. Waits for the compilation and returns its errors. |
| `capture_frame` | Renders the next frame and returns it as a PNG image plus its size (`WxH frame`). Optional `path` (a `.png` to keep), `buffer` (a render pass such as `u_buffer0`, `u_doubleBuffer0`, `u_scene`, `u_sceneNormal` instead of the final frame) and `timeout_ms` (default 10000). |
| `diff_frames` | Compares two PNGs (`a`, `b`), or `a` against the live frame when `b` is omitted. Returns mean error, RMSE, PSNR, % of pixels over `threshold`, the bounding box of the changes and a heatmap image. Optional `buffer`, `heatmap_path`. |
| `benchmark` | Renders at full speed for `duration_ms` and returns frame, CPU and GPU time (ms) and fps. The same numbers are in the `stats` command. |
| `capture_variants` | `{variants: [{name, commands}], restore?, buffer?}`: runs each variant's commands (uniforms, defines, camera, …), waits for recompilation and returns one image per variant plus per-variant errors. |
| `capture_turntable` | `{frames?: 8}`: orbits the camera around its target, returns one image per view and restores the camera. |

Resources:
- `glslviewer://shader/fragment` and `glslviewer://shader/vertex` (sources with `#include`s resolved);
- `glslviewer://errors` (JSON);
- `glslviewer://commands`.

### Introspection through commands (`run_command`)

| Want | Commands |
|---|---|
| Errors | `errors`, `errors,all`, `errors,wait` |
| Sources / includes | `frag`, `vert`, `dependencies`, `defines`, `files` |
| Uniforms | `uniforms,all\|active\|defined\|textures\|buffers\|cubemaps\|lights\|cameras`, `u_name,1.0,2.0` (set a uniform) |
| Render passes / textures | `buffers,list`, `textures,list`, `streams` |
| Scene | `models`, `model,<name>,…`, `materials`, `lights`, `camera_position`, `camera_look_at`, `camera_fov`, … |
| Rendering state | `define,KEY[,VALUE]`, `undefine,KEY`, `floor`, `sky`, `cubemap`, `plot`, … |
| Output | `screenshot,<file>`, `record`, `wait,<s>` |

Run `help` or see [COMMANDS.md](COMMANDS.md) for the full list.

### WASM

MCP is not compiled into the WASM build, which keeps the module small. The page drives the same commands through exported functions instead:
- `Module.ccall('query', 'string', ['string'], ['errors'])` returns the captured output;
- `Module.ccall('command', null, ['string'], ['camera_position,0,0,5'])` queues a command;
- `setFrag` and `setVert` set shader sources.

A web page can bridge these to an agent itself.
