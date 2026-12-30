# Commands

Commands are comma-separated (`command,arg1,arg2`). They can be sent:

- at startup with `-e <command>` / `-E <command>` (see [ARGUMENTS.md](ARGUMENTS.md)),
- interactively in the console (unless `--noncurses`),
- over OSC when a port is open (`-p <port>`),
- from AI agents through MCP (`run_command` tool, see [AGENTS.md](AGENTS.md#agentic-integration-mcp)),
- from JavaScript when compiled to WASM (`Module.command("...")`).

Most getters/setters follow the pattern **"no args → print current value, with args → set it."** In the tables, `[ ]` marks optional arguments and `|` marks a choice.

Wherever `on|off` is accepted, `true|false`, `yes|no` and `1|0` work too (case insensitive). Any other value is an error.

## Info & meta

| Command | Description |
|---|---|
| `help[,<command>]` | Print help for one or all commands. |
| `version` | Return the glslViewer version. |
| `about` | About glslViewer. |
| `glsl_version` | Return the GLSL version. |
| `defines` | List active `#define` flags (see [DEFINES.md](DEFINES.md)). |
| `uniforms[,all\|active\|defined\|textures\|buffers\|cubemaps\|lights\|cameras\|on\|off]` | List uniforms (see [UNIFORMS.md](UNIFORMS.md)); `on/off` toggles the on-screen panel. |
| `files` | List loaded/watched files. |
| `dependencies[,vert\|frag]` | List `#include` dependencies of the vertex/fragment shader (or both). |
| `pixel_density` | Return the pixel density. |

## Time, playback & capture

| Command | Description |
|---|---|
| `time` | Return `u_time` (elapsed seconds). |
| `time,<seconds>\|off` | Freeze `u_time` to a fixed value (and `u_delta` to 1/60) for deterministic renders, or resume it with `off`. |
| `delta` | Return `u_delta` (seconds between frames). |
| `date` | Return `u_date` as `YYYY, M, D, secs`. |
| `reset` | Reset the timestamp back to zero. |
| `fps` | Return or set the frames-per-second cap. |
| `fullFps[,on\|off]` | Render at full FPS (vs. on-change). |
| `vsync[,on\|off]` | Enable/disable VSync (on by default). |
| `wait,<seconds>` | Wait N seconds before running the next command. |
| `update` | Force all uniforms to be updated. |
| `screenshot[,<filename>[,<pass>]]` | Save a screenshot, or one render pass instead of the final frame (`u_buffer0`, `u_doubleBuffer0`, `u_sceneBuffer0`, `u_scene`, `u_sceneNormal`, `u_scenePosition`; see `buffers,list`). |
| `stats[,reset\|json]` | Rolling render statistics of the last frames, in ms: time between frames, CPU time and GPU time (when the driver supports timer queries). Frames only render when something changes, so use `fullFps,on` to benchmark. |
| `sequence,<from_sec>,<to_sec>[,<fps>]` | Save a PNG sequence between two seconds (default 24 fps). |
| `secs,<A>,<B>[,<fps>]` | Save images from second A to B (default 24 fps). |
| `frames,<A>,<B>[,<fps>]` | Save images from frame A to B (default 24 fps). |
| `record,<file>,<A>,<B>[,<fps>]` | Record a video from second A to B (default 24 fps). |
| `max_mem_in_queue,<bytes>` | Max memory used by the image-save queue. |

## Window & viewport

| Command | Description |
|---|---|
| `window_size[,<width>,<height>]` | Return or set the window size (applied on the next frame). |
| `window_width` | Return the window width. |
| `window_height` | Return the window height. |
| `screen_size` | Return the screen size. |
| `viewport` | Return the viewport size. |
| `mouse` | Return the mouse position. |
| `cursor[,on\|off]` | Show/hide the cursor. |

## Shaders

| Command | Description |
|---|---|
| `frag[,<filename>]` | Return, or save to file, the fragment shader source. |
| `vert[,<filename>]` | Return, or save to file, the vertex shader source. |
| `reload[,<filename>]` | Reload one or all files. |
| `errors[,all\|wait[,<ms>]]` | Print shader compilation errors/warnings mapped to their original file and line. `all` lists the state of every shader (main, buffers, passes, models…); `wait` blocks until the next compilation (default 5000 ms). |
| `define,<KEYWORD>[,<VALUE>]` | Add a `#define` to the shader (see [DEFINES.md](DEFINES.md)). |
| `undefine,<KEYWORD>` | Remove a `#define`. |
| `error_screen,on\|off` | Enable/disable the magenta error screen on shader errors. |
| `debug[,on\|off]` | Show/hide debug elements, or return their status. |
| `track[,on\|off\|average\|samples]` | Start/stop render-time tracking. |
| `plot[,off\|luma\|red\|green\|blue\|rgb\|fps\|ms]` | Show/hide an on-screen histogram or FPS/ms plot. |

## Scene, models & materials

| Command | Description |
|---|---|
| `models[,clear\|reset]` | Print all model names; `clear` unloads every model (their `model,...` properties are kept and re-applied if they load again); `reset` forgets every `model,...` property, restoring each model's transform and defines. |
| `model,<name>` | Print a model's info: VBO, defines, final transform, per-model textures/uniforms, visibility. `<name>` can be a single model or a whole file (see below). |
| `model,<name>,load,<path>` | Load a geometry file under its own name, so the same file can be placed several times (instances). Reloaded on file change. Blocks until loaded when run from the console. |
| `model,<name>,position[,<x>,<y>,<z>]` | Get/set position. The legacy form `model,<name>,<x>,<y>,<z>` still works. |
| `model,<name>,rotation[,<rx>,<ry>,<rz>]` | Get/set rotation as Euler angles in degrees (XYZ order). With 4 values `<qx>,<qy>,<qz>,<qw>` sets a quaternion; getting always prints a quaternion. |
| `model,<name>,scale[,<s>\|<sx>,<sy>,<sz>]` | Get/set uniform or per-axis scale. |
| `model,<name>,matrix[,<16 floats>\|identity]` | Get/set the *base* matrix (column-major), applied first, before scale/rotation/position. Useful to fix a file's frame or recentre it. |
| `model,<name>,transform` | Print the final model matrix (read only). Composition: `position * rotation * scale * matrix`. |
| `model,<name>,define[,<KEY>[,<VALUE>]]` | Add a `#define` only for this model (value may contain commas, e.g. `vec3(1.0,0.4,0.4)`); no key lists them. |
| `model,<name>,undefine,<KEY>` | Remove a per-model define. |
| `model,<name>,texture[,<u_name>,<path>]` | This model samples `<path>` as `<u_name>`, overriding a scene texture of the same name; no args lists them. |
| `model,<name>,untexture,<u_name>` | Remove a per-model texture. |
| `model,<name>,uniform[,<u_name>,<v1>[,...]]` | Per-model uniform: 1–4 values (float/vecN), 9 (mat3) or 16 (mat4, column-major); no args lists them. |
| `model,<name>,ununiform,<u_name>` | Remove a per-model uniform. |
| `model,<name>,visible[,on\|off\|toggle]` | Show/hide the model in every pass (color, normal, position, buffers, shadows, debug). |
| `model,<name>,transparent[,on\|off\|toggle]` | Draw the mesh in the blended pass (alpha blend, no depth write). Splats are always blended. |
| `model,<name>,reset` | Forget everything set on `<name>`: transform back to identity, its defines removed. |
| `materials` / `material,<name>` | List materials, or print a material's defines. |
| `origin[,<x>,<y>,<z>]` | Get or set the scene origin. |
| `generate_sdf[,<padding>[,<resolution>]]` | Build a 3D SDF texture of loaded models (default padding 0.01, resolution 6). |
| `bboxes[,on\|off]` | Show/hide model bounding boxes. |
| `axis[,on\|off]` | Show/hide the axis gizmo. |
| `grid[,on\|off]` | Show/hide the grid. |

**How `model,<name>,...` works**

- `<name>` is normalised like model names (lowercase, underscores), so `Skull-B` targets `skull_b`.
- A name targets either one model, or — as a group — every sub-model the file loaded under that name
  (e.g. `skull` → `skull_bottom`, `skull_top`). Groups come from file ownership, not name prefixes, so `skull`
  never affects an instance called `skull_b`. When both a group and an exact model match, they compose like a
  scene graph: file first, then the model.
- Properties are stored by name and re-applied after every (re)load, after `models,clear`, or when the model is
  loaded later, so they can be set before the model exists. Defines set with `-D`/`define` before a model
  loads also apply to it.
- Blended models (splats and `transparent,on` meshes) are drawn after opaque ones, sorted back to front by
  the camera distance to their transformed bounding-box center.
- Scene center/area (and so the default camera framing) follow the *transformed* bounding boxes.

Example:

```
glslViewer assets/skull.obj -e model,skull_b,load,assets/skull.obj \
    -e model,skull_b,position,0.3,0,0 -e model,skull_b,rotation,0,45,0 -e model,skull_b,define,TINT,vec3(1.0,0.4,0.4)
```

### Procedural geometry (replace the loaded geometry)

| Command | Description |
|---|---|
| `plane[,<subd>]` | Load a plane. |
| `pcl_plane[,<subd>]` | Load a plane as a point cloud. |
| `sphere[,<resolution>]` | Load a sphere. |
| `pcl_sphere[,<resolution>]` | Load a sphere as a point cloud. |
| `icosphere[,<resolution>]` | Load an icosphere. |
| `cylinder[,<radius>,<height>,...]` | Load a cylinder. |

## Floor & rendering state

| Command | Description |
|---|---|
| `floor[,on\|off\|toggle\|res\|<subD_level>]` | Show/hide the floor or set its subdivision level. |
| `floor_color[,<r>,<g>,<b>]` | Get or set the skybox ground color. |
| `blend[,alpha\|add\|multiply\|screen\|substract]` | Get or set the blend mode. |
| `depth_test[,on\|off]` | Turn depth testing on/off. |
| `culling[,none\|front\|back\|both]` | Get or set the face-culling mode. |
| `dynamic_shadows[,on\|off]` | Get or set dynamic shadows. |

## Textures & buffers

| Command | Description |
|---|---|
| `textures[,on\|off\|list]` | Show/hide the input-textures debug column, or list textures. |
| `buffers[,show\|hide\|list]` | Show/hide the render-pass debug column, or list buffers. |

## Environment & sky

| Command | Description |
|---|---|
| `cubemaps` | List all cubemaps. |
| `cubemap[,on\|off\|toggle\|sh]` | Show/hide the cubemap, or return its spherical harmonics. |
| `sky[,on\|off]` | Show/hide the procedural skybox. |
| `sun_elevation[,<degrees>]` | Get or set the sun elevation (requires `sky,on`). |
| `sun_azimuth[,<degrees>]` | Get or set the sun azimuth (requires `sky,on`). |
| `sky_turbidity[,<value>]` | Get or set the sky turbidity. |

## Lights

The `light_*` commands act on the primary light (`u_light`); the `shadow_*` ones on every light.

| Command | Description |
|---|---|
| `lights` | Print all light-related uniforms. |
| `light_type[,directional\|point\|spot]` | Get or set the type of light. Each casts its own kind of shadows. |
| `light_position[,<x>,<y>,<z>]` | Get or set the light position. For directional lights, where the sun is (it also sets the direction). |
| `light_direction[,<x>,<y>,<z>]` | Get or set the direction the light travels (directional and spot lights). |
| `light_look_at,<x>,<y>,<z>` | Point the light towards a position. |
| `light_spot_angle[,<degrees>[,<blend>]]` | Get or set the half angle of a spot light's cone and the fraction of it (0..1) that fades out. |
| `light_color[,<r>,<g>,<b>]` | Get or set the light color. |
| `light_falloff[,<value>]` | Get or set the falloff distance of point and spot lights (0 or less: none). |
| `light_intensity[,<value>]` | Get or set the light intensity. |
| `shadow_resolution[,<size>]` | Get or set the shadow map size: each cascade gets one of this size, each of the six faces of a point light half of it. |
| `shadow_cascades[,<1-4>]` | Get or set the cascades of directional shadows. 1 covers the whole scene; more give sharper shadows near the camera in large scenes. |
| `shadow_bias[,<normal>,<depth>]` | Get or set how far (in shadow map texels) lookups move along the normal and towards the light. Raise it against acne, lower it if shadows detach. |
| `shadow_softness[,<texels>]` | Get or set the radius of the shadow filter in texels (0: hard shadows). |

## Camera

| Command | Description |
|---|---|
| `camera[,<name>\|default\|list]` | Select the active camera, or list named cameras. |
| `camera_distance[,<dist>]` | Get or set the camera distance to the target. |
| `camera_type[,ortho\|perspective]` | Get or set the projection type. |
| `camera_fov[,<fov>]` | Get or set the vertical field of view in degrees (default 40; VERA and `u_cameraFov` use radians internally). Looking through a CSV/COLMAP camera it reports that camera's real FOV, and setting it zooms a copy while keeping the principal point. |
| `camera_position[,<x>,<y>,<z>]` | Get or set the camera position. |
| `camera_move,<x>,<y>,<z>` | Move the camera position. |
| `camera_look_at[,<x>,<y>,<z>]` | Point the camera toward a position. |
| `camera_exposure[,<aperture>,<shutter>,<sensitivity>]` | Get or set the physical camera exposure. |

### Camera animations

These play continuously **until the user does a mouse gesture** (click/drag/scroll),
which cancels the animation and hands control back to manual interaction. Use
`camera,stop` to cancel programmatically. `camera,speed` also scales the animated
transition when selecting a COLMAP named camera.

| Command | Description |
|---|---|
| `camera,orbit` | Spin continuously around the target (elevation & distance held, departs from the current azimuth). |
| `camera,arc[,<deg=180>]` | Ping-pong the azimuth within ±deg/2 around the start (−90° then +90° for 180°). Anchored to the target. |
| `camera,dolly[,<min>,<max>]` | Oscillate the distance to the target between min and max. |
| `camera,truck,<dist>` | Slide along the camera's local X by ±dist/2 (look direction unchanged). |
| `camera,pedestal,<dist>` | Slide along the camera's local Y by ±dist/2. |
| `camera,pan,<angle>` | Pivot the view about the local Y axis by ±angle/2. |
| `camera,tilt,<angle>` | Pivot the view about the local X axis by ±angle/2. |
| `camera,roll,<angle>` | Pivot the view about the local Z axis by ±angle/2. |
| `camera,speed,<number>` | Global multiplier for all camera animations **and** the COLMAP camera transition. |
| `camera,stop` (or `camera,off`) | Cancel any running camera animation. |

## Streams (video / camera / image sequences / audio)

| Command | Description |
|---|---|
| `streams[,stop\|play\|restart\|frame\|speed\|prevs[,<value>]]` | List streams, or get/set global stream speed/previous-frames. |
| `stream,<name>,stop\|play\|speed\|time[,<value>]` | Play/stop, or change speed/time of a specific stream. |

## Control

| Command | Description |
|---|---|
| `exit`, `quit`, `q` | Close glslViewer. |
