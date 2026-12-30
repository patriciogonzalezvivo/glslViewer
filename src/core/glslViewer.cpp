#include "glslViewer.h"

#include <sys/stat.h>   // stat
#include <algorithm>    // std::find
#include <fstream>
#include <sstream>
#include <math.h>
#include <memory>
#include <set>
#include <thread>
#include <chrono>

#include "tools/job.h"
#include "tools/text.h"
#include "tools/record.h"
#include "tools/console.h"

#include "vera/window.h"
#include "vera/ops/fs.h"
#include "vera/ops/draw.h"
#include "vera/ops/geom.h"
#include "vera/ops/math.h"
#include "vera/ops/image.h"
#include "vera/ops/pixel.h"
#include "vera/ops/meshes.h"
#include "vera/ops/string.h"
#include "vera/shaders/defaultShaders.h"
#include "vera/xr/holoPlay.h"

#include "glm/gtx/matrix_transform_2d.hpp"
#include "glm/gtx/rotate_vector.hpp"

#if defined(DEBUG)

#define TRACK_BEGIN(A) if (uniforms.tracker.isRunning()) uniforms.tracker.begin(A); 
#define TRACK_END(A) if (uniforms.tracker.isRunning()) uniforms.tracker.end(A); 

#else 

#define TRACK_BEGIN(A)
#define TRACK_END(A) 

#endif

// Namespace prefix derived from a geometry file path (directory + extension
// stripped, purified). Used to keep the models of several geometry files apart
// in the shared scene map and to hot-reload them independently.
static std::string geomPrefix(const std::string& _path) {
    std::string base = vera::getFilename(_path);
    std::string ext = vera::getExt(_path);
    if (!ext.empty() && base.size() > ext.size() + 1)
        base = base.substr(0, base.size() - ext.size() - 1);
    return vera::toLower( vera::toUnderscore( vera::purifyString(base) ) );
}

// Name a geometry file loads under: its explicit name (instances), else its filename.
std::string GlslViewer::geometryName(const WatchFile& _file) {
    if (!_file.name.empty())
        return vera::toLower( vera::toUnderscore( vera::purifyString(_file.name) ) );
    return geomPrefix(_file.path);
}

// ------------------------------------------------------------------------- CONTRUCTOR
GlslViewer::GlslViewer(): 
    screenshotFile(""), lenticular(""), quilt_resolution(-1), quilt_tile(-1), 
    frag_index(-1), vert_index(-1), geom_index(-1), 
    verbose(false), cursor(true), help(false), fxaa(false),
    // Main Vert/Frag/Geom
    m_frag_source(""), m_vert_source(""),
    // Buffers
    m_buffers_total(0),
    m_doubleBuffers_total(0),
    m_pyramid_total(0),
    m_flood_total(0),
    // PostProcessing
    m_postprocessing(false),
    // Plot helpers
    m_plot(PLOT_OFF), m_plot_texture(nullptr),

    // Record
    #if defined(SUPPORT_MULTITHREAD_RECORDING)
    m_task_count(0),
    /** allow 500 MB to be used for the image save queue **/
    m_max_mem_in_queue(500 * 1024 * 1024),
    m_save_threads(std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1)),
    #endif

    // Scene
    m_view2d(1.0), m_time_offset(0.0), m_fixed_time(-1.0f),
    m_camera_elevation(0.0), m_camera_azimuth(0.0), m_camera_id("default"),
    m_camera_az_constrained(false), m_camera_az_min(-180.0f), m_camera_az_max(180.0f),
    m_camera_el_constrained(false), m_camera_el_min(-89.0f), m_camera_el_max(89.0f),
    m_camera_az_origin(0.0f), m_camera_el_origin(0.0f),
    m_camera_transitioning(false), m_camera_transition_time(0.0f), m_camera_transition_duration(0.6f),
    m_camera_transition_from_pos(0.0f), m_camera_transition_from_rot(1.0f, 0.0f, 0.0f, 0.0f), m_camera_transition_from_proj(1.0f),
    m_cam_anim_speed(1.0f),
    m_cam_idle_timeout(0.0f), m_cam_idle_elapsed(0.0f),
    m_cam_base_pos(0.0f), m_cam_base_target(0.0f), m_cam_base_rot(1.0f, 0.0f, 0.0f, 0.0f), m_cam_base_az(0.0f), m_cam_base_el(0.0f), m_cam_base_dist(1.0f),
    m_cam_resume_restore(false), m_cam_pre_pos(0.0f), m_cam_pre_target(0.0f), m_cam_pre_rot(1.0f, 0.0f, 0.0f, 0.0f),
    m_cam_resuming(false), m_cam_resume_time(0.0f), m_cam_resume_from_pos(0.0f), m_cam_resume_from_rot(1.0f, 0.0f, 0.0f, 0.0f),
    m_error_screen(vera::SHOW_MAGENTA_SHADER),
    m_change_viewport(true), m_camera_interaction(false), m_update_buffers(true), m_initialized(false), 

    // Debug
    m_showTextures(false), m_showPasses(false)
{
    // set vera scene values to uniforms
    vera::scene( (vera::Scene*)&uniforms );

    // TIME UNIFORMS
    //
    uniforms.functions["u_frame"] = UniformFunction( "int", [&](vera::Shader& _shader) {
        if (isRecording()) _shader.setUniform("u_frame", getRecordingFrame());
        _shader.setUniform("u_frame", (int)uniforms.getFrame() );
    }, 
    [&]() { 
        if (isRecording()) return vera::toString( getRecordingFrame() );
        else return vera::toString(uniforms.getFrame(), 1); 
    } );

    uniforms.functions["u_play"] = UniformFunction( "int", [&](vera::Shader& _shader) {
        _shader.setUniform("u_play", uniforms.isPlaying()? 1 : 0);
    }, 
    [&]() { 
        return vera::toString( uniforms.isPlaying()? 1 : 0 );
    } );

    uniforms.functions["u_time"] = UniformFunction( "float", [&](vera::Shader& _shader) {
        if (m_fixed_time >= 0.0f)
            _shader.setUniform("u_time", m_fixed_time);
        else if (vera::getWindowStyle() == vera::EMBEDDED) 
            _shader.setUniform("u_time", float(uniforms.getFrame()) * vera::getRestSec());
        else if (isRecording()) 
            _shader.setUniform("u_time", getRecordingTime());
        else 
            _shader.setUniform("u_time", float(vera::getTime()) - m_time_offset);
    }, 
    [&]() {  
        if (m_fixed_time >= 0.0f) return vera::toString( m_fixed_time );
        else if (isRecording()) return vera::toString( getRecordingTime() );
        else return vera::toString(vera::getTime() - m_time_offset); 
    } );

    uniforms.functions["u_delta"] = UniformFunction("float", [&](vera::Shader& _shader) {
        if (m_fixed_time >= 0.0f) _shader.setUniform("u_delta", 1.0f / 60.0f);
        else if (isRecording()) _shader.setUniform("u_delta", getRecordingDelta());
        else _shader.setUniform("u_delta", float(vera::getDelta()));
    }, 
    [&]() { 
        if (isRecording()) return vera::toString( getRecordingDelta() );
        else return vera::toString(vera::getDelta());
    });

    uniforms.functions["u_date"] = UniformFunction("vec4", [](vera::Shader& _shader) {
        _shader.setUniform("u_date", vera::getDate());
    },
    []() { return vera::toString(vera::getDate().x, 0) + "," + vera::toString(vera::getDate().y, 0) + "," + vera::toString(vera::getDate().z, 0) + "," + vera::toString(vera::getDate().w, 2); });

    // MOUSE
    uniforms.functions["u_mouse"] = UniformFunction("vec2", [](vera::Shader& _shader) {
        _shader.setUniform("u_mouse", vera::getMousePositionFlipped());
    },
    []() { return vera::toString(vera::getMouseX(),1) + "," + vera::toString(vera::getMouseYFlipped(),1); } );

    // VIEWPORT
    uniforms.functions["u_pixelDensity"] = UniformFunction("float", [](vera::Shader& _shader) {
        _shader.setUniform("u_pixelDensity", vera::pixelDensity());
    },
    []() { return vera::toString(vera::getViewport().x,1) + "," + vera::toString(vera::getViewport().y,1) + "," + vera::toString(vera::getViewport().z,1) + "," + vera::toString(vera::getViewport().w,1); });
    uniforms.functions["u_resolution"]= UniformFunction("vec2", [](vera::Shader& _shader) {
        _shader.setUniform("u_resolution", float(vera::getWindowWidth()), float(vera::getWindowHeight()));
    },
    []() { return vera::toString((float)vera::getWindowWidth(),1) + "," + vera::toString((float)vera::getWindowHeight(),1); });

    // True only on frames where the *user* moved the camera (orbit, pan, zoom, scroll);
    // camera animations/transitions move it too (u_cameraChange) but never raise this.
    uniforms.functions["u_cameraDrag"] = UniformFunction("bool", [this](vera::Shader& _shader) {
        _shader.setUniform("u_cameraDrag", m_camera_interaction);
    },
    [this]() { 
        return vera::toString(m_camera_interaction);
    });

    uniforms.functions["u_resolutionChange"] = UniformFunction("bool", [this](vera::Shader& _shader) {
        _shader.setUniform("u_resolutionChange", m_change_viewport);
    },
    [this]() { 
        return vera::toString(m_change_viewport);
        return std::string("");
    });

    // SCENE
    uniforms.functions["u_view2d"] = UniformFunction("mat3", [this](vera::Shader& _shader) {
        _shader.setUniform("u_view2d", m_view2d);
    });


    uniforms.functions["u_modelViewProjectionMatrix"] = UniformFunction("mat4");
}

GlslViewer::~GlslViewer() {
    #if defined(SUPPORT_MULTITHREAD_RECORDING)
    /** make sure every frame is saved before exiting **/
    if (m_task_count > 0)
        std::cout << "saving remaining frames to disk, this might take a while ..." << std::endl;
    
    while (m_task_count > 0)
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    
    #endif
}

// ------------------------------------------------------------------------- SET

// Pushes _cam's pose into the u_cameraTransformMatrix/u_cameraProjectionMatrix
// uniforms (used both when a selection completes instantly and on every
// frame of an animated transition).
void GlslViewer::applyCameraMatrixUniforms(vera::Camera* _cam) {
    std::vector<float> camera_transform(16);
    const glm::mat4& tm = _cam->getTransformMatrix();
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            camera_transform[i * 4 + j] = tm[j][i];
    uniforms.set("u_cameraTransformMatrix", camera_transform);

    std::vector<float> camera_projection(16);
    const glm::mat4& pm = _cam->getProjectionMatrix();
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            camera_projection[i * 4 + j] = pm[j][i];
    uniforms.set("u_cameraProjectionMatrix", camera_projection);
}

// The actual "arrive at camera _id" logic -- runs immediately for an
// unanimated selection, or once an animated transition's eased time reaches
// 1.0 (see updateCameraTransition()). Identical to the original
// (pre-animation) selectCamera() body.
void GlslViewer::finishCameraSelection(const std::string& _id) {
    m_camera_id = _id;
    uniforms.activeCamera = uniforms.cameras[_id];

    // This specific loaded camera object's crop rectangle was last computed
    // whenever it was previously active (or at load time, if never) -- while
    // it sat inactive the window may have been resized, which only ever
    // refreshes "default"'s viewport (see onWindowResize/updateCameraTransition).
    // Refresh it now so switching to this camera doesn't snap to a stale,
    // wrong-sized crop from an earlier window size.
    uniforms.activeCamera->setViewport(vera::getWindowWidth(), vera::getWindowHeight());

    // Selecting a camera orbits around the loaded model's
    // bounding-box center -- NOT world origin, which for a raw
    // COLMAP scene is an arbitrary point unrelated to where the
    // reconstruction actually placed the model. Mouse/keyboard
    // interaction (pan, fly, etc.) can still move this target
    // afterwards, same as any other camera.
    //
    // The pivot itself is the model center projected onto this
    // camera's OWN current viewing ray, not the raw center --
    // setTarget() below calls lookAt(), which snaps the camera
    // to face the pivot exactly. A real photographed camera is
    // essentially never aimed precisely at the geometric bbox
    // centroid, so using the raw center would visibly "recenter"
    // (tilt/pan) the very first time you select the camera, even
    // before any interaction. Projecting onto the current
    // viewing ray picks the closest point the camera is already
    // looking at exactly, so this sets up the correct orbit
    // distance/pivot with zero reorientation.
    glm::vec3 modelCenter = m_sceneRender.getCenter();
    glm::vec3 camPos = uniforms.activeCamera->getPosition();
    glm::vec3 camForward = -uniforms.activeCamera->getZAxis();
    float viewDist = glm::dot(modelCenter - camPos, camForward);
    glm::vec3 current_target = (viewDist > 0.001f) ? (camPos + camForward * viewDist) : modelCenter;

    uniforms.cameras["default"]->setWorldUp(uniforms.activeCamera->getWorldUp());
    uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
    uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
    uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
    uniforms.cameras["default"]->bFlipped = uniforms.activeCamera->bFlipped;

    applyCameraMatrixUniforms(uniforms.activeCamera);

    // Set the orbit pivot on default camera (this won't affect
    // activeCamera) WITHOUT reorienting it -- setTarget() calls
    // lookAt(target, worldUp), which would re-roll this specific
    // camera to match the *averaged* worldUp instead of its own
    // true roll. This keeps "default" an exact copy of the real
    // camera pose until the user actually orbits.
    uniforms.cameras["default"]->setOrbitTarget(current_target);

    // Calculate orbital parameters (azimuth/elevation) from the default
    // camera's now-synced position/target/up, ready for when the user
    // starts orbiting.
    uniforms.cameras["default"]->getOrbitAngles(m_camera_azimuth, m_camera_elevation);

    // Snapshot this as the origin for "camera,constrain,..." -- interaction
    // limits are offsets from how this camera actually faced when selected,
    // not from world-frame azimuth/elevation zero (see m_camera_az_origin).
    m_camera_az_origin = m_camera_azimuth;
    m_camera_el_origin = m_camera_elevation;

    std::string camera_texture_name = "_camera" + _id;
    if (uniforms.textures.find(camera_texture_name) != uniforms.textures.end())
        uniforms.textures["u_cameraTex"] = uniforms.textures[camera_texture_name];
}

bool GlslViewer::selectCamera(const std::string& _id, bool _animate) {
    if (uniforms.cameras.find(_id) == uniforms.cameras.end())
        return false;

    if (!_animate || m_camera_transition_duration <= 0.0f || uniforms.activeCamera == nullptr) {
        m_camera_transitioning = false;
        finishCameraSelection(_id);
        return true;
    }

    // Animate: capture wherever the camera actually is right now (a raw
    // loaded camera, "default" mid-orbit, or "default" mid an earlier
    // transition) as the starting pose, park activeCamera on "default" (the
    // only camera object it's safe to keep mutating frame to frame -- the
    // raw loaded cameras must stay pristine, see finishCameraSelection()),
    // and let updateCameraTransition() ease it toward the target each frame.
    vera::Camera* defaultCam = uniforms.cameras["default"];

    m_camera_transition_from_pos  = uniforms.activeCamera->getPosition();
    m_camera_transition_from_rot  = uniforms.activeCamera->getOrientationQuat();
    m_camera_transition_from_proj = uniforms.activeCamera->getProjectionMatrix();

    defaultCam->setWorldUp(uniforms.activeCamera->getWorldUp());
    defaultCam->setPosition(m_camera_transition_from_pos);
    defaultCam->setOrientation(m_camera_transition_from_rot);
    defaultCam->setProjection(m_camera_transition_from_proj);
    defaultCam->bFlipped = uniforms.activeCamera->bFlipped;
    uniforms.activeCamera = defaultCam;
    applyCameraMatrixUniforms(defaultCam);

    m_camera_id = _id;
    m_camera_transitioning = true;
    m_camera_transition_time = 0.0f;
    m_camera_transition_target_id = _id;

    return true;
}

// Advances the in-flight animated camera transition (if any) by one frame's
// worth of time -- called once per frame from renderPrep(). Eases "default"'s
// position/orientation/projection from the captured starting pose toward the
// target camera, then hands off to finishCameraSelection() once done.
// Camera animation/transition clocks follow the recording clock while a clip is
// being captured (frames are rendered at a fixed step, not in wall-clock time).
static inline float cameraDelta() {
    return isRecording() ? getRecordingDelta() : (float)vera::getDelta();
}

// A clip that starts at second `_sec` should show the camera as it is then, not
// as it is at second 0: play the running camera animations forward.
void GlslViewer::fastForwardCamera(float _sec) {
    if (_sec <= 0.0f) return;
    float dt = _sec * glm::max(m_cam_anim_speed, 0.0f);
    for (int i = 1; i < CAM_ANIM_COUNT; i++)
        if (m_cam_anims[i].active)
            m_cam_anims[i].phase += dt;
}

void GlslViewer::updateCameraTransition() {
    if (!m_camera_transitioning)
        return;

    if (uniforms.cameras.find(m_camera_transition_target_id) == uniforms.cameras.end()) {
        m_camera_transitioning = false;
        return;
    }

    // camera,speed scales the named-camera transition too (shared multiplier).
    m_camera_transition_time += cameraDelta() * glm::max(m_cam_anim_speed, 0.0f);
    float t = glm::clamp(m_camera_transition_time / m_camera_transition_duration, 0.0f, 1.0f);
    float eased = t * t * (3.0f - 2.0f * t); // smoothstep ease-in-out

    vera::Camera* defaultCam = uniforms.cameras["default"];
    vera::Camera* targetCam  = uniforms.cameras[m_camera_transition_target_id];
    uniforms.set("u_cameraTrg", targetCam->getPosition().x, targetCam->getPosition().y, targetCam->getPosition().z);

    defaultCam->setPosition(glm::mix(m_camera_transition_from_pos, targetCam->getPosition(), eased));
    defaultCam->setOrientation(glm::slerp(m_camera_transition_from_rot, targetCam->getOrientationQuat(), eased));

    glm::mat4 toProj = targetCam->getProjectionMatrix();
    glm::mat4 proj;
    for (int i = 0; i < 4; i++)
        proj[i] = glm::mix(m_camera_transition_from_proj[i], toProj[i], eased);
    defaultCam->setProjection(proj);

    applyCameraMatrixUniforms(defaultCam);
    vera::flagChange();

    uniforms.set("u_cameraPct", t);
    if (t > 0.0f && t < 1.0f) {
        std::string camera_texture_name = "_camera" + m_camera_transition_target_id;
        if (uniforms.textures.find(camera_texture_name) != uniforms.textures.end())
            uniforms.textures["u_cameraNextTex"] = uniforms.textures[camera_texture_name];
    }

    if (t >= 1.0f) {
        m_camera_transitioning = false;
        finishCameraSelection(m_camera_transition_target_id);
    }
}

// Begin (or stack) a camera animation. If no mode is currently active this
// captures the current pose of the interactive "default" camera as the base
// every mode's offset is applied against (drift-free, and it stops cleanly
// wherever it is when cancelled); if another mode is already running, this
// one is added on top of that same base instead of re-capturing it, so the
// already-running mode doesn't jump. _a/_b carry the per-mode parameter(s):
// amplitude in degrees (arc/pan/tilt/roll) or world units (truck/pedestal),
// or min/max distance (dolly).
void GlslViewer::startCameraAnimation(CameraAnim _mode, float _a, float _b) {
    if (uniforms.activeCamera == nullptr)
        return;

    // Take over from any in-flight named-camera transition and animate the
    // interactive "default" camera (mirrors onMousePress) so a loaded COLMAP
    // camera's pristine pose isn't mutated.
    m_camera_transitioning = false;

    vera::CamerasMap::iterator dit = uniforms.cameras.find("default");
    if (dit != uniforms.cameras.end() && uniforms.activeCamera != dit->second) {
        vera::Camera* def = dit->second;
        def->setWorldUp(uniforms.activeCamera->getWorldUp());
        def->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
        def->setProjection(uniforms.activeCamera->getProjectionMatrix());
        def->setLockedAspect(uniforms.activeCamera->getLockedAspect());
        def->bFlipped = uniforms.activeCamera->bFlipped;
        uniforms.activeCamera = def;
    }

    vera::Camera* cam = uniforms.activeCamera;

    bool anyActive = false;
    for (int i = 1; i < CAM_ANIM_COUNT; i++)
        if (m_cam_anims[i].active) anyActive = true;

    if (!anyActive) {
        // Resync the target with the current view direction (same as
        // onMousePress) so orbit-anchored moves don't jump.
        glm::vec3 v = cam->getPosition() - cam->getTarget();
        float dist = glm::length(v);
        if (dist > 0.001f && glm::dot(glm::normalize(v), cam->getZAxis()) < 0.99f)
            cam->setTarget(cam->getPosition() - cam->getZAxis() * dist);

        // Capture the shared base pose for this animation session.
        m_cam_base_pos = cam->getPosition();
        m_cam_base_target = cam->getTarget();
        m_cam_base_rot = cam->getOrientationQuat();
        cam->getOrbitAngles(m_cam_base_az, m_cam_base_el);
        m_cam_base_dist = glm::length(m_cam_base_pos - m_cam_base_target);
        if (m_cam_base_dist < 0.001f)
            m_cam_base_dist = 1.0f;
    }

    CameraAnimState& s = m_cam_anims[_mode];
    s.active = true;
    s.phase = 0.0f;
    s.amp = _a;
    s.min = _a;   // dolly: min distance
    s.max = _b;   // dolly: max distance

    // A fresh request for this mode supersedes anything camera,resume had
    // queued for it.
    m_cam_anim_paused[_mode] = false;

    vera::flagChange();
}

// Called by mouse/scroll gestures to interrupt any running animation(s).
// Remembers which modes were active (so camera,resume,<sec> can restart them
// later) and resets the idle timer.
void GlslViewer::cancelCameraAnimation() {
    bool anyActive = false;
    for (int i = 1; i < CAM_ANIM_COUNT; i++) {
        if (m_cam_anims[i].active) {
            m_cam_anim_paused[i] = true;
            anyActive = true;
        }
        m_cam_anims[i].active = false;
    }

    // camera,resume,animation,true -- snapshot the pose the camera had right
    // before this interaction, so camera,resume can ease back to it.
    if (anyActive && m_cam_resume_restore && uniforms.activeCamera != nullptr) {
        vera::Camera* cam = uniforms.activeCamera;
        m_cam_pre_pos = cam->getPosition();
        m_cam_pre_target = cam->getTarget();
        m_cam_pre_rot = cam->getOrientationQuat();
    }

    m_cam_idle_elapsed = 0.0f;
    // A fresh gesture also interrupts any in-flight ease-back transition.
    m_cam_resuming = false;
}

// camera,resume,animation,true path: start easing the camera from its current
// (post-interaction) pose back to the pose captured in cancelCameraAnimation().
void GlslViewer::beginCameraResume() {
    if (uniforms.activeCamera == nullptr)
        return;

    vera::Camera* cam = uniforms.activeCamera;
    m_cam_resuming = true;
    m_cam_resume_time = 0.0f;
    m_cam_resume_from_pos = cam->getPosition();
    m_cam_resume_from_rot = cam->getOrientationQuat();
}

// Advances the ease-back transition started by beginCameraResume(). Mirrors
// updateCameraTransition()'s timing/easing (m_cam_anim_speed over
// m_camera_transition_duration seconds). Once it reaches the pre-interaction
// pose, resumes the paused animation from wherever its phase was left --
// unlike startCameraAnimation(), which always resets phase to 0.
void GlslViewer::updateCameraResume() {
    if (uniforms.activeCamera == nullptr) {
        m_cam_resuming = false;
        return;
    }
    vera::Camera* cam = uniforms.activeCamera;

    m_cam_resume_time += cameraDelta() * glm::max(m_cam_anim_speed, 0.0f);
    float t = glm::clamp(m_cam_resume_time / m_camera_transition_duration, 0.0f, 1.0f);
    float eased = t * t * (3.0f - 2.0f * t); // smoothstep ease-in-out

    cam->setPosition(glm::mix(m_cam_resume_from_pos, m_cam_pre_pos, eased));
    cam->setOrientation(glm::slerp(m_cam_resume_from_rot, m_cam_pre_rot, eased));

    applyCameraMatrixUniforms(cam);
    vera::flagChange();

    if (t < 1.0f)
        return;

    m_cam_resuming = false;
    // setOrbitTarget(), not setTarget(): the latter calls lookAt() and would
    // rebuild orientation from position+target+worldUp alone, discarding any
    // roll baked into m_cam_pre_rot (e.g. from a paused pan/tilt/roll
    // animation) and snapping away from the pose we just eased to -- exactly
    // the jump this is fixing.
    cam->setOrbitTarget(m_cam_pre_target);

    // Re-derive the animation's base pose from the restored pose (each mode's
    // phase is deliberately left untouched, so they continue rather than
    // restart).
    m_cam_base_pos = m_cam_pre_pos;
    m_cam_base_target = m_cam_pre_target;
    m_cam_base_rot = m_cam_pre_rot;
    cam->getOrbitAngles(m_cam_base_az, m_cam_base_el);
    m_cam_base_dist = glm::length(m_cam_base_pos - m_cam_base_target);
    if (m_cam_base_dist < 0.001f)
        m_cam_base_dist = 1.0f;
    m_camera_azimuth = m_cam_base_az;
    m_camera_elevation = m_cam_base_el;

    for (int i = 1; i < CAM_ANIM_COUNT; i++) {
        if (m_cam_anim_paused[i]) {
            m_cam_anims[i].active = true;
            m_cam_anim_paused[i] = false;
        }
    }
    m_cam_idle_elapsed = 0.0f;
}

// Applies camera,constrain,az|el,<min>,<max> (offsets in degrees from
// m_camera_az/el_origin) to a candidate orbit angle pair. Shared by manual
// drag (onMouseDrag) and CAM_ORBIT/CAM_ARC animation (updateCameraAnimation)
// so both respect the same limits.
void GlslViewer::constrainOrbitAngles(float& _az, float& _el) {
    if (m_camera_az_constrained) {
        // _az can accumulate without wrapping (e.g. a long-running camera,orbit
        // animation keeps adding degrees), so normalize its offset from the
        // origin into (-180,180] before clamping -- orbit() is periodic in
        // azimuth, so this never changes the resulting camera pose.
        float offset = fmodf(_az - m_camera_az_origin + 180.0f, 360.0f);
        if (offset < 0.0f) offset += 360.0f;
        offset -= 180.0f;
        offset = glm::clamp(offset, m_camera_az_min, m_camera_az_max);
        _az = m_camera_az_origin + offset;
    }
    if (m_camera_el_constrained)
        _el = glm::clamp(_el, m_camera_el_origin + m_camera_el_min, m_camera_el_origin + m_camera_el_max);
}

// Advance every active camera animation one frame and combine them into a
// single pose. Everything is computed as an offset from the captured base
// pose so the oscillation never drifts. Modes are grouped into three channels
// that combine independently of each other:
//   - orbit-family (orbit/arc drive azimuth, dolly drives distance) -- summed,
//     then applied via one cam->orbit(az,el,dist) call.
//   - translate-family (truck/pedestal) -- world-space offsets summed and
//     applied to position+target.
//   - rotate-family (pan/tilt/roll) -- composed on top via Node's incremental
//     pan()/tilt()/roll(), in that fixed order (only order-sensitive if two or
//     more are stacked together, same caveat as Euler angles).
// Called once per frame from renderPrep(); cancelled by any mouse gesture.
void GlslViewer::updateCameraAnimation() {
    // camera,resume,animation,true: ease-back transition in progress towards
    // the pre-interaction pose (see beginCameraResume/updateCameraResume).
    if (m_cam_resuming) {
        updateCameraResume();
        return;
    }

    bool anyActive = false;
    for (int i = 1; i < CAM_ANIM_COUNT; i++)
        if (m_cam_anims[i].active) anyActive = true;

    if (!anyActive) {
        // camera,resume,<sec>: count idle time towards restarting whatever
        // animation(s) a mouse gesture just interrupted.
        bool anyPaused = false;
        for (int i = 1; i < CAM_ANIM_COUNT; i++)
            if (m_cam_anim_paused[i]) anyPaused = true;

        if (anyPaused && m_cam_idle_timeout > 0.0f) {
            m_cam_idle_elapsed += cameraDelta();
            if (m_cam_idle_elapsed >= m_cam_idle_timeout) {
                if (m_cam_resume_restore)
                    beginCameraResume();
                else {
                    for (int i = 1; i < CAM_ANIM_COUNT; i++) {
                        if (m_cam_anim_paused[i]) {
                            CameraAnim mode = (CameraAnim)i;
                            float a = m_cam_anims[mode].amp;
                            float b = m_cam_anims[mode].max;
                            m_cam_anim_paused[mode] = false;
                            startCameraAnimation(mode, a, b);
                        }
                    }
                }
            }
        }
        return;
    }

    if (uniforms.activeCamera == nullptr) {
        for (int i = 1; i < CAM_ANIM_COUNT; i++)
            m_cam_anims[i].active = false;
        return;
    }

    vera::Camera* cam = uniforms.activeCamera;
    float dt = cameraDelta() * glm::max(m_cam_anim_speed, 0.0f);
    for (int i = 1; i < CAM_ANIM_COUNT; i++)
        if (m_cam_anims[i].active)
            m_cam_anims[i].phase += dt;

    // --- orbit-family channel: orbit/arc offset azimuth, dolly offsets
    // distance; combined into one cam->orbit(az,el,dist) call. ---
    float az = m_cam_base_az;
    float el = m_cam_base_el;
    float dist = m_cam_base_dist;
    bool orbitFamilyActive = false;

    if (m_cam_anims[CAM_ORBIT].active) {
        // Continuous spin around the target (~30 deg/sec at speed 1).
        az += m_cam_anims[CAM_ORBIT].phase * 30.0f;
        orbitFamilyActive = true;
    }
    if (m_cam_anims[CAM_ARC].active) {
        // Symmetric +/-1 ping-pong (smooth ease at the extremes); negative
        // first so arc sweeps -half before +half.
        float s = -sinf(m_cam_anims[CAM_ARC].phase);
        az += (m_cam_anims[CAM_ARC].amp * 0.5f) * s;
        orbitFamilyActive = true;
    }
    if (m_cam_anims[CAM_DOLLY].active) {
        float u = 0.5f - 0.5f * cosf(m_cam_anims[CAM_DOLLY].phase); // [0,1], starts at min
        dist = glm::mix(m_cam_anims[CAM_DOLLY].min, m_cam_anims[CAM_DOLLY].max, u);
        orbitFamilyActive = true;
    }
    constrainOrbitAngles(az, el);

    // --- translate-family channel: truck/pedestal offsets summed into one
    // position/target shift. ---
    glm::vec3 translateOffset(0.0f);
    if (m_cam_anims[CAM_TRUCK].active) {
        float s = -sinf(m_cam_anims[CAM_TRUCK].phase);
        glm::vec3 axis = m_cam_base_rot * glm::vec3(1.0f, 0.0f, 0.0f);
        translateOffset += axis * (m_cam_anims[CAM_TRUCK].amp * 0.5f * s);
    }
    if (m_cam_anims[CAM_PEDESTAL].active) {
        float s = -sinf(m_cam_anims[CAM_PEDESTAL].phase);
        glm::vec3 axis = m_cam_base_rot * glm::vec3(0.0f, 1.0f, 0.0f);
        translateOffset += axis * (m_cam_anims[CAM_PEDESTAL].amp * 0.5f * s);
    }
    glm::vec3 targetNow = m_cam_base_target + translateOffset;

    if (orbitFamilyActive) {
        // orbit() pivots around the camera's current target -- keep it at
        // targetNow (which may itself be moving if truck/pedestal are
        // stacked on top) without reorienting first: orbit()'s own lookAt
        // immediately overwrites orientation anyway (setOrbitTarget, not
        // setTarget, so we don't reorient twice).
        cam->setOrbitTarget(targetNow);
        cam->orbit(az, el, dist);
        m_camera_azimuth = az;
        m_camera_elevation = el;
    }
    else {
        cam->setPosition(m_cam_base_pos + translateOffset);
        cam->setOrientation(m_cam_base_rot);
        cam->setOrbitTarget(targetNow);
    }

    // --- rotate-family channel: pan/tilt/roll composed on top of whichever
    // orientation the channels above produced. ---
    if (m_cam_anims[CAM_PAN].active) {
        float s = -sinf(m_cam_anims[CAM_PAN].phase);
        cam->pan(m_cam_anims[CAM_PAN].amp * 0.5f * s);
    }
    if (m_cam_anims[CAM_TILT].active) {
        float s = -sinf(m_cam_anims[CAM_TILT].phase);
        cam->tilt(m_cam_anims[CAM_TILT].amp * 0.5f * s);
    }
    if (m_cam_anims[CAM_ROLL].active) {
        float s = -sinf(m_cam_anims[CAM_ROLL].phase);
        cam->roll(m_cam_anims[CAM_ROLL].amp * 0.5f * s);
    }

    applyCameraMatrixUniforms(cam);
    vera::flagChange();
}

void GlslViewer::commandsInit(CommandList &_commands ) {

    _commands.push_back(Command("errors", [&](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 1) {
            std::cout << shaderErrorsToString(shaderErrors(false));
            return true;
        }
        else if (values[1] == "all" && values.size() == 2) {
            std::cout << shaderErrorsToString(shaderErrors(true));
            return true;
        }
        else if (values[1] == "wait" && values.size() <= 3) {
            // Wait for the next shader compilation (ex: after editing a file) and report
            int timeout = values.size() == 3 ? vera::toInt(values[2]) : 5000;
            uint64_t before = vera::getShaderCompileCount();
            if (vera::waitForShaderCompile(before, timeout, 250) == before)
                std::cout << "// no shader was compiled in " << timeout << "ms" << std::endl;
            std::cout << shaderErrorsToString(shaderErrors(false));
            return true;
        }
        return false;
    },
    "errors[,all|wait[,<ms>]]", "print shader compilation errors/warnings mapped to their files. 'all' lists every shader state, 'wait' waits for the next compilation", false, vera::COMMAND_READ_ONLY));

    // Add Sandbox Commands
    // ----------------------------------------
    _commands.push_back(Command("debug", [&](const std::string& _line){
        if (_line == "debug") {
            std::string rta = m_showPasses ? "on" : "off";
            std::cout << "buffers," << rta << std::endl; 
            rta = m_showTextures ? "on" : "off";
            std::cout << "textures," << rta << std::endl;
            if (uniforms.models.size() > 0) {
                rta = m_sceneRender.showGrid ? "on" : "off";
                std::cout << "grid," << rta << std::endl; 
                rta = m_sceneRender.showAxis ? "on" : "off";
                std::cout << "axis," << rta << std::endl; 
                rta = m_sceneRender.showBBoxes ? "on" : "off";
                std::cout << "bboxes," << rta << std::endl;
            }
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            bool on;
            if (values.size() == 2 && vera::parseBool(values[1], on)) {
                m_showPasses = on;
                m_showTextures = on;
                console_uniforms( on );
                if (uniforms.models.size() > 0) {
                    m_sceneRender.showGrid = on;
                    m_sceneRender.showAxis = on;
                    m_sceneRender.showBBoxes = on;
                    if (on)
                        addDefine("DEBUG", "on");
                    else
                        delDefine("DEBUG");
                }
                // if (values[1] == "on") {
                //     m_plot = PLOT_FPS;
                //     m_plot_shader.addDefine("PLOT_VALUE", "color.rgb += digits(uv * 0.1 + vec2(0.105, -0.01), value.r * 60.0, 1.0);");
                // }
                // else {
                //     m_plot = PLOT_OFF;
                //     m_plot_shader.delDefine("PLOT_VALUE");
                // }
                return true;
            }
        }
        return false;
    },
    "debug[,on|off]", "show/hide debug elements or return the status of them", false));

    _commands.push_back(Command("track", [&](const std::string& _line){
        if (_line == "track") {
            std::cout << "track," << (uniforms.tracker.isRunning() ? "on" : "off") << std::endl; 
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2) {

                if ((values[1] == "on" || values[1] == "start" | values[1] == "begin") &&
                    !uniforms.tracker.isRunning() ) 
                    uniforms.tracker.start();
                else if (   (values[1] == "off" || values[1] == "stop" | values[1] == "end") &&
                            uniforms.tracker.isRunning() ) 
                    uniforms.tracker.stop();
                    
                else if (values[1] == "average") 
                    std::cout << uniforms.tracker.logAverage();

                else if (values[1] == "samples")
                    std::cout << uniforms.tracker.logSamples();

                else if (values[1] == "framerate")
                    std::cout << uniforms.tracker.logFramerate();
            }

            else if (values.size() == 3) {

                if (values[1] == "average" && 
                    vera::haveExt(values[2],"csv") ) {
                    std::ofstream out(values[2]);
                    out << uniforms.tracker.logAverage();
                    out.close();
                }

                else if (values[1] == "average")
                    std::cout << uniforms.tracker.logAverage( values[2] );

                else if (   values[1] == "samples" && 
                            vera::haveExt(values[2],"csv") ) {
                    std::ofstream out(values[2]);
                    out << "track,timeStampMs,durationMs\n";
                    out << uniforms.tracker.logSamples();
                    out.close();
                }

                else if (values[1] == "samples")
                    std::cout << uniforms.tracker.logSamples(values[2]);
                    
            }
            else if (values.size() == 4) {

                if (values[1] == "average" && 
                    vera::haveExt(values[3],"csv") ) {
                    std::ofstream out( values[3] );
                    out << uniforms.tracker.logAverage( values[2] );
                    out.close();
                }

                else if (   values[1] == "samples" && 
                    vera::haveExt(values[3],"csv") ) {
                    std::ofstream out( values[3] );
                    out << uniforms.tracker.logSamples( values[2] );
                    out.close();
                }

            }
            return values.size() >= 2 && values.size() <= 4;
        }
        return false;
    },
    "track[,on|off|average|samples]", "start/stop tracking rendering time", false));

    _commands.push_back(Command("glsl_version", [&](const std::string& _line){ 
        if (_line == "glsl_version") {
            // Force the output in floats
            std::cout << vera::getVersionNumber() << std::endl;
            return true;
        }
        return false;
    },
    "glsl_version", "return GLSL Version", false));

    _commands.push_back(Command("error_screen", [&](const std::string& _line){ 
        if (_line == "error_screen") {
            std::string rta = (m_error_screen == vera::SHOW_MAGENTA_SHADER) ? "on" : "off";
            std::cout << "error_screen," << rta << std::endl; 
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            bool on;
            if (values.size() == 2 && vera::parseBool(values[1], on)) {
                m_error_screen = on ? vera::SHOW_MAGENTA_SHADER : vera::REVERT_TO_PREVIOUS_SHADER;
                return true;
            }
        }
        return false;
    },
    "error_screen,on|off", "enable/disable magenta screen on errors", false));

    _commands.push_back(Command("plot", [&](const std::string& _line){
        if (_line == "plot") {
            std::cout << plot_options[m_plot] << std::endl; 
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values[0] == "plot" && values.size() == 2) {
                m_plot_shader.setSource(vera::getDefaultSrc(vera::FRAG_PLOT), vera::getDefaultSrc(vera::VERT_DYNAMIC_BILLBOARD));
                m_plot_shader.delDefine("PLOT_VALUE");

                using plot_value_display_t = std::tuple<std::string, PlotType, std::string>;
                const std::vector<plot_value_display_t> plot_metadata = {
                    {"off", PLOT_OFF, ""}
                    , {"luma", PLOT_LUMA, "color.rgb = vec3(step(st.y, data.a)); color += stroke(fract(st.x * 5.0), 0.5, 0.025) * 0.1;"}
                    , {"red", PLOT_RED, "color.rgb = vec3(step(st.y, data.r), 0.0, 0.0);  color += stroke(fract(st.x * 5.0), 0.5, 0.025) * 0.1;"}
                    , {"green", PLOT_GREEN, "color.rgb = vec3(0.0, step(st.y, data.g), 0.0);  color += stroke(fract(st.x * 5.0), 0.5, 0.025) * 0.1;"}
                    , {"blue", PLOT_BLUE, "color.rgb = vec3(0.0, 0.0, step(st.y, data.b));  color += stroke(fract(st.x * 5.0), 0.5, 0.025) * 0.1;"}
                    , {"rgb", PLOT_RGB, "color += stroke(fract(st.x * 5.0), 0.5, 0.025) * 0.1;"}
                    , {"fps", PLOT_FPS,"color.rgb += digits(uv * 0.1 + vec2(0.0, -0.01), value.r * 60.0, 1.0); color += stroke(fract(st.y * 3.0), 0.5, 0.05) * 0.1;"}
                    , {"ms", PLOT_MS, "color.rgb += digits(uv * 0.1 + vec2(0.105, -0.01), value.r * 60.0, 1.0); color += stroke(fract(st.y * 3.0), 0.5, 0.05) * 0.1;"}
                };

                if (values[1] == "toggle") {
                    auto carousel = std::vector<PlotType>{PLOT_OFF, PLOT_LUMA, PLOT_RGB, PLOT_FPS};
                    const auto it = std::find_if(std::begin(carousel), std::end(carousel), [&](const PlotType& s){return m_plot == s;});
                    if(it != std::end(carousel)) {
                        std::rotate(std::begin(carousel), std::next(it), std::end(carousel));
                        const auto it = std::find_if(std::begin(plot_metadata), std::end(plot_metadata), [&](const plot_value_display_t& s){return carousel.front() == std::get<1>(s);});
                        values[1] = std::get<0>(*it);
                    }
                }

                if (values[1] == "off") 
                    m_plot = PLOT_OFF;
                else {
                    const auto it = std::find_if(std::begin(plot_metadata), std::end(plot_metadata), [&](const plot_value_display_t& i){return std::get<0>(i) == values[1];});
                    if(it != std::end(plot_metadata)) {
                        m_plot = std::get<1>(*it);
                        m_plot_shader.addDefine("PLOT_VALUE", std::get<2>(*it));
                        
                        // Flag change to ensure histogram is generated on next frame
                        if (m_plot == PLOT_LUMA || m_plot == PLOT_RGB || m_plot == PLOT_RED || m_plot == PLOT_GREEN || m_plot == PLOT_BLUE)
                            vera::flagChange();
                    }
                }
                m_update_buffers = true;
                return true;
            }
        }
        return false;
    },
    "plot[,off|luma|red|green|blue|rgb|fps|ms]", "show/hide a histogram or FPS plot on screen", false));

    _commands.push_back(Command("reset", [&](const std::string& _line){
        if (_line == "reset") {
            m_time_offset = vera::getTime();
            return true;
        }
        return false;
    },
    "reset", "reset timestamp back to zero", false));

    _commands.push_back(Command("time", [&](const std::string& _line){ 
        if (_line == "time") {
            // Force the output in floats
            std::cout << std::setprecision(6) << (m_fixed_time >= 0.0f ? m_fixed_time : (vera::getTime() - m_time_offset)) << std::endl;
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line, ',');
            if (values.size() == 2 && values[0] == "time") {
                // time,<seconds> freezes u_time (and u_delta = 1/60) for deterministic renders; time,off resumes it
                m_fixed_time = (values[1] == "off") ? -1.0f : std::max(0.0f, vera::toFloat(values[1]));
                return true;
            }
        }
        return false;
    },
    "time[,<seconds>|off]", "return u_time, the elapsed time. With a value it freezes u_time to it (deterministic renders), 'off' resumes it.", false));

    _commands.push_back(Command("defines", [&](const std::string& _line){ 
        if (_line == "defines") {
            if (uniforms.models.size() > 0) {
                m_sceneRender.printDefines();
                uniforms.printDefines();
            }
            else
                m_canvas_shader.printDefines();
            
            return true;
        }
        return false;
    },
    "defines", "return a list of active defines", false));
    
    _commands.push_back(Command("uniforms", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');

        if (values[0] != "uniforms")
            return false;

        if (values.size() == 1) {
            uniforms.printAvailableUniforms(false);
            uniforms.printDefinedUniforms();
            return true;
        }
        else if (values[1] == "all") {
            uniforms.printAvailableUniforms(true);
            uniforms.printDefinedUniforms();
            uniforms.printBuffers();
            uniforms.printTextures();
            uniforms.printStreams();
            uniforms.printCubemaps();
            uniforms.printLights();
            uniforms.printCameras();
            m_sceneRender.printBuffers();
            return true;
        }
        else if (values[1] == "active") {
            uniforms.printAvailableUniforms(false);
            uniforms.printDefinedUniforms();
            return true;
        }
        else if (values[1] == "defined") {
            uniforms.printDefinedUniforms(true);
            return true;
        }
        else if (values[1] == "textures") {
            uniforms.printTextures();
            uniforms.printBuffers();
            m_sceneRender.printBuffers();
            uniforms.printStreams();
            return true;
        }
        else if (values[1] == "buffers") {
            uniforms.printBuffers();
            m_sceneRender.printBuffers();
            return true;
        }
        else if (values[1] == "streams") {
            uniforms.printStreams();
            return true;
        }
        else if (values[1] == "cubemaps") {
            uniforms.printCubemaps();
            return true;
        }
        else if (values[1] == "cameras") {
            uniforms.printCameras();
            return true;
        }
        else if (values[1] == "lights") {
            uniforms.printLights();
            return true;
        }
        bool on;
        if (vera::parseBool(values[1], on)) { 
            console_uniforms( on );
            return true; 
        }

        return false;
    },
    "uniforms[,all|active|defined|textures|buffers|cubemaps|lights|cameras|on|off]", "return a list of uniforms", false));

    _commands.push_back(Command("textures", [&](const std::string& _line){ 
        if (_line == "textures") {
            std::cout << (m_showTextures ? "on" : "off") << std::endl;
            return true;
        }
        else if (_line == "textures,list") {
            uniforms.printTextures();
            uniforms.printStreams();
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2) {
                bool on = !m_showTextures;
                if (values[1] != "toggle" && !vera::parseBool(values[1], on))
                    return false;
                m_showTextures = on;
                return true;
            }
        }
        return false;
    },
    "textures[,on|off|list]", "Show/hide textures on viewport, or return the list of textures", false));

    _commands.push_back(Command("buffer", [&](const std::string& _line){ 
        if (_line == "buffers") {
            std::cout << (m_showPasses ? "on" : "off") << std::endl;
            return true;
        }
        else if (_line == "buffers,list") {
            uniforms.printBuffers();
            m_sceneRender.printBuffers();
            if (m_postprocessing) {
                if (lenticular.size() > 0)
                    std::cout << "LENTICULAR";
                else if (fxaa)
                    std::cout << "FXAA";
                else
                    std::cout << "Custom";
                std::cout << " postProcessing pass" << std::endl;
            }
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');

            if (values.size() == 2) {
                bool on = !m_showPasses;
                if (values[1] == "show" || values[1] == "hide")
                    on = values[1] == "show";
                else if (values[1] != "toggle" && !vera::parseBool(values[1], on))
                    return false;
                m_showPasses = on;
                return true;
            }
            else if (values.size() == 3) {
                size_t i = vera::toInt(values[1]);
                bool on;
                if (i < uniforms.buffers.size() && vera::parseBool(values[2], on)) {
                    uniforms.buffers[i]->enabled = on;
                    return true;
                }
            }
        }
        return false;
    },
    "buffers[,show|hide|list]", "Show/hide buffer on viewport, or return the list of buffers", false));

    // CUBEMAPS
    _commands.push_back(Command("cubemaps", [&](const std::string& _line){
        if (_line == "cubemaps") {
            uniforms.printCubemaps();
            return true;
        }
        return false;
    },
    "cubemaps", "print all cubemaps"));

    _commands.push_back(Command("cubemap", [&](const std::string& _line){
        if (_line == "cubemap") {
            std::string rta = m_sceneRender.showCubebox ? "on" : "off";
            std::cout << rta << std::endl; 
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2) {
                if (values[1] == "sh") {
                    uniforms.printCubemapSH();
                    return true;
                }
                bool on = !m_sceneRender.showCubebox;
                if (values[1] != "toggle" && !vera::parseBool(values[1], on))
                    return false;

                m_sceneRender.showCubebox = on;
                if (on) {
                    addDefine("SCENE_SH_ARRAY", "u_SH");
                    addDefine("SCENE_CUBEMAP", "u_cubeMap");
                }
                else {
                    delDefine("SCENE_SH_ARRAY");
                    delDefine("SCENE_CUBEMAP");
                }
                return true;
            }
        }
        return false;
    },
    "cubemap[,on|off|toggle|sh]", "show/hide cubemap or return the spherical harmonics of it"));

    _commands.push_back(Command("sky", [&](const std::string& _line){
        if (_line == "sky") {
            std::string rta = (m_sceneRender.showCubebox && uniforms.activeCubemap == uniforms.cubemaps["default"]) ? "on" : "off";
            std::cout << rta << std::endl; 
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2) {
                bool on = !m_sceneRender.showCubebox;
                if (values[1] != "toggle" && !vera::parseBool(values[1], on))
                    return false;

                m_sceneRender.showCubebox = on;
                if (on) {
                    uniforms.activeCubemap = uniforms.cubemaps["default"];
                    addDefine("SCENE_SH_ARRAY", "u_SH");
                    addDefine("SCENE_CUBEMAP", "u_cubeMap");
                }
                else {
                    delDefine("SCENE_SH_ARRAY");
                    delDefine("SCENE_CUBEMAP");
                }
                return true;
            }
        }
        return false;
    },
    "sky[,on|off]", "show/hide skybox"));

    _commands.push_back(Command("sun_elevation", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {

            float elevation = glm::radians( vera::toFloat(values[1]) );
            float azimuth = uniforms.getSunAzimuth();

            addDefine("SCENE_SH_ARRAY", "u_SH");
            addDefine("SCENE_CUBEMAP", "u_cubeMap");
            addDefine("SUN", "u_light");
            uniforms.setSunPosition(azimuth, elevation, glm::length( uniforms.lights["default"]->getPosition() ));
            uniforms.activeCubemap = uniforms.cubemaps["default"];
            return true;
        }
        else {
            std::cout << uniforms.getSunElevation() << std::endl;
            return true;
        }
        return false;
    },
    "sun_elevation[,<degrees>]", "get or set the sun elevation in degrees (remember to skybox,on)."));

    _commands.push_back(Command("sun_azimuth", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {

            float elevation = uniforms.getSunElevation();
            float azimuth = glm::radians( vera::toFloat(values[1]) );

            addDefine("SUN", "u_light");
            addDefine("SCENE_SH_ARRAY", "u_SH");
            addDefine("SCENE_CUBEMAP", "u_cubeMap");
            uniforms.setSunPosition(azimuth, elevation, glm::length( uniforms.lights["default"]->getPosition() ) );
            uniforms.activeCubemap = uniforms.cubemaps["default"];

            return true;
        }
        else {
            std::cout << uniforms.getSunAzimuth() << std::endl;
            return true;
        }
        return false;
    },
    "sun_azimuth[,<degrees>]", "get or set the sun azimuth in degrees (remember to skybox,on)."));

    _commands.push_back(Command("sky_turbidity", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            uniforms.setSkyTurbidity( vera::toFloat(values[1]) );
            uniforms.activeCubemap = uniforms.cubemaps["default"];
            return true;
        }
        else {
            std::cout << uniforms.getSkyTurbidity() << std::endl;
            return true;
        }
        return false;
    },
    "sky_turbidity[,<sky_turbidty>]", "get or set the sky turbidity."));

    // LIGHT
    // The commands act on the primary light: "default" (u_light), or the first one when a scene replaced it
    auto primaryLight = [&]() -> vera::Light* {
        vera::LightsMap::iterator it = uniforms.lights.find("default");
        if (it == uniforms.lights.end())
            it = uniforms.lights.begin();
        return it != uniforms.lights.end() ? it->second : nullptr;
    };

    _commands.push_back(Command("lights", [&](const std::string& _line){ 
        if (_line == "lights") {
            uniforms.printLights();
            return true;
        }
        return false;
    },
    "lights", "print all light related uniforms"));

    _commands.push_back(Command("light_type", [&, primaryLight](const std::string& _line){
        static const char* names[] = { "directional", "point", "spot" };
        vera::Light* light = primaryLight();
        if (!light)
            return false;
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 1) {
            std::cout << names[light->getLightType()] << std::endl;
            return true;
        }
        else if (values.size() == 2) {
            for (int i = 0; i < 3; i++)
                if (values[1] == names[i]) {
                    light->setType((vera::LightType)i);
                    return true;
                }
        }
        return false;
    },
    "light_type[,directional|point|spot]", "get or set the type of light"));

    _commands.push_back(Command("light_position", [&, primaryLight](const std::string& _line){ 
        vera::Light* light = primaryLight();
        if (!light)
            return false;
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 4) {
            glm::vec3 pos(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3]));
            // a directional light is the sun: keep the sky in sync
            if (light->getLightType() == vera::LIGHT_DIRECTIONAL && uniforms.lights.find("default") != uniforms.lights.end() && light == uniforms.lights["default"])
                uniforms.setSunPosition(pos);
            else
                light->setPosition(pos);
            return true;
        }
        else if (values.size() == 1) {
            glm::vec3 pos = light->getPosition();
            std::cout << pos.x << ',' << pos.y << ',' << pos.z << std::endl;
            return true;
        }
        return false;
    },
    "light_position[,<x>,<y>,<z>]", "get or set the light position (for directional lights, the direction it comes from)"));

    _commands.push_back(Command("light_direction", [&, primaryLight](const std::string& _line){
        vera::Light* light = primaryLight();
        if (!light)
            return false;
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 4) {
            glm::vec3 dir(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3]));
            if (glm::length(dir) == 0.0f) {
                std::cerr << "light_direction can't be 0,0,0" << std::endl;
                return false;
            }
            if (light->getLightType() == vera::LIGHT_DIRECTIONAL && uniforms.lights.find("default") != uniforms.lights.end() && light == uniforms.lights["default"])
                uniforms.setSunPosition(-glm::normalize(dir) * std::max(glm::length(light->getPosition()), 1.0f));
            else
                light->setDirection(dir);
            return true;
        }
        else if (values.size() == 1) {
            glm::vec3 dir = light->direction;
            std::cout << dir.x << ',' << dir.y << ',' << dir.z << std::endl;
            return true;
        }
        return false;
    },
    "light_direction[,<x>,<y>,<z>]", "get or set the direction the light travels (directional and spot lights)"));

    _commands.push_back(Command("light_look_at", [&, primaryLight](const std::string& _line){
        vera::Light* light = primaryLight();
        std::vector<std::string> values = vera::split(_line,',');
        if (light && values.size() == 4) {
            glm::vec3 target(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3]));
            glm::vec3 dir = target - light->getPosition();
            if (glm::length(dir) == 0.0f) {
                std::cerr << "light_look_at: the target is at the light position" << std::endl;
                return false;
            }
            light->setDirection(dir);
            return true;
        }
        return false;
    },
    "light_look_at,<x>,<y>,<z>", "point the light (spot or directional) towards a position"));

    _commands.push_back(Command("light_spot_angle", [&, primaryLight](const std::string& _line){
        vera::Light* light = primaryLight();
        if (!light)
            return false;
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2 || values.size() == 3) {
            float blend = values.size() == 3 ? vera::toFloat(values[2]) : light->spotBlend;
            light->setSpotAngle(glm::radians(vera::toFloat(values[1])), blend);
            return true;
        }
        else if (values.size() == 1) {
            std::cout << glm::degrees(light->spotAngle) << ',' << light->spotBlend << std::endl;
            return true;
        }
        return false;
    },
    "light_spot_angle[,<degrees>[,<blend>]]", "get or set the half angle of a spot light cone, and the fraction of it (0..1) that fades out"));

    _commands.push_back(Command("light_color", [&, primaryLight](const std::string& _line){ 
        vera::Light* light = primaryLight();
        if (!light)
            return false;
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 4) {
            light->setColor(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3]));
            return true;
        }
        else if (values.size() == 1) {
            glm::vec3 color = light->color;
            std::cout << color.x << ',' << color.y << ',' << color.z << std::endl;
            return true;
        }
        return false;
    },
    "light_color[,<r>,<g>,<b>]", "get or set the light color"));

    _commands.push_back(Command("light_falloff", [&, primaryLight](const std::string& _line){ 
        vera::Light* light = primaryLight();
        if (!light)
            return false;
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            light->setFallOff(vera::toFloat(values[1]));
            return true;
        }
        else if (values.size() == 1) {
            std::cout << light->falloff << std::endl;
            return true;
        }
        return false;
    },
    "light_falloff[,<value>]", "get or set the light falloff distance (point and spot lights, 0 or less: none)"));

    _commands.push_back(Command("light_intensity", [&, primaryLight](const std::string& _line){ 
        vera::Light* light = primaryLight();
        if (!light)
            return false;
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            light->setIntensity(vera::toFloat(values[1]));
            return true;
        }
        else if (values.size() == 1) {
            std::cout << light->intensity << std::endl;
            return true;
        }
        return false;
    },
    "light_intensity[,<value>]", "get or set the light intensity"));

    // SHADOWS (every light)
    _commands.push_back(Command("shadow_resolution", [&, primaryLight](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            int size = vera::toInt(values[1]);
            if (size < 64 || size > 16384) {
                std::cerr << "shadow_resolution should be between 64 and 16384" << std::endl;
                return false;
            }
            for (vera::LightsMap::iterator it = uniforms.lights.begin(); it != uniforms.lights.end(); ++it)
                it->second->setShadowResolution(size);
            return true;
        }
        else if (values.size() == 1 && primaryLight()) {
            vera::Light* light = primaryLight();
            std::cout << light->getShadowResolution();
            if (light->getShadowTilesTotal() > 0)
                std::cout << " (atlas " << light->getShadowMap()->getWidth() << "x" << light->getShadowMap()->getHeight() << ", " << light->getShadowTilesTotal() << " tiles)";
            std::cout << std::endl;
            return true;
        }
        return false;
    },
    "shadow_resolution[,<size>]", "get or set the size of the shadow map of each light: each cascade gets one of this size and each of the six faces of a point light half of it"));

    _commands.push_back(Command("shadow_cascades", [&, primaryLight](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            int cascades = vera::toInt(values[1]);
            if (cascades < 1 || cascades > vera::LIGHT_SHADOW_CASCADES_MAX) {
                std::cerr << "shadow_cascades should be between 1 and " << vera::LIGHT_SHADOW_CASCADES_MAX << std::endl;
                return false;
            }
            for (vera::LightsMap::iterator it = uniforms.lights.begin(); it != uniforms.lights.end(); ++it)
                it->second->setShadowCascades(cascades);
            return true;
        }
        else if (values.size() == 1 && primaryLight()) {
            std::cout << primaryLight()->getShadowCascades() << std::endl;
            return true;
        }
        return false;
    },
    "shadow_cascades[,<1-4>]", "get or set the number of cascades of directional shadows: 1 covers the whole scene, more split the view for sharper shadows near the camera"));

    _commands.push_back(Command("shadow_bias", [&, primaryLight](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 3) {
            for (vera::LightsMap::iterator it = uniforms.lights.begin(); it != uniforms.lights.end(); ++it)
                it->second->setShadowBias(vera::toFloat(values[1]), vera::toFloat(values[2]));
            return true;
        }
        else if (values.size() == 1 && primaryLight()) {
            std::cout << primaryLight()->getShadowNormalBias() << ',' << primaryLight()->getShadowDepthBias() << std::endl;
            return true;
        }
        return false;
    },
    "shadow_bias[,<normal>,<depth>]", "get or set how far (in shadow map texels) lookups move along the normal and towards the light. Raise it against acne, lower it if shadows detach"));

    _commands.push_back(Command("shadow_softness", [&, primaryLight](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            for (vera::LightsMap::iterator it = uniforms.lights.begin(); it != uniforms.lights.end(); ++it)
                it->second->setShadowSoftness(vera::toFloat(values[1]));
            return true;
        }
        else if (values.size() == 1 && primaryLight()) {
            std::cout << primaryLight()->getShadowSoftness() << std::endl;
            return true;
        }
        return false;
    },
    "shadow_softness[,<texels>]", "get or set the radius of the shadow filter in texels (0: hard shadows)"));

    // CAMERA
    _commands.push_back(Command("camera_distance", [&](const std::string& _line){ 
        if (!uniforms.activeCamera) 
            return false;

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            if (uniforms.activeCamera != uniforms.cameras["default"]) {
                uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
                uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
                uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
                
                uniforms.activeCamera = uniforms.cameras["default"];
            }
            float dist = vera::toFloat(values[1]);
            uniforms.activeCamera->orbit(m_camera_azimuth, m_camera_elevation, dist);

            return true;
        }
        else {
            
            std::cout << uniforms.activeCamera->getDistance() << std::endl;
            return true;
        }
        return false;
    },
    "camera_distance[,<dist>]", "get or set the camera distance to the target"));

    _commands.push_back(Command("camera_type", [&](const std::string& _line){ 
        if (!uniforms.activeCamera) 
            return false;

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            if (uniforms.activeCamera != uniforms.cameras["default"]) {
                uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
                uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
                uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
                
                uniforms.activeCamera = uniforms.cameras["default"];
            }
            if (values[1] == "ortho")
                uniforms.activeCamera->setProjection(vera::ProjectionType::ORTHO);
            else if (values[1] == "perspective")
                uniforms.activeCamera->setProjection(vera::ProjectionType::PERSPECTIVE);
            return true;
        }
        else {
            vera::ProjectionType type = uniforms.activeCamera->getProjectionType();
            if (type == vera::ProjectionType::ORTHO)
                std::cout << "ortho" << std::endl;
            else
                std::cout << "perspective" << std::endl;
            
            return true;
        }
        return false;
    },
    "camera_type[,<ortho|perspective>]", "get or set the camera type"));

    _commands.push_back(Command("camera_fov", [&](const std::string& _line){ 
        if (!uniforms.activeCamera) 
            return false;

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            // Never mutate a camera loaded from a cameras CSV: zoom a copy on "default".
            if (uniforms.activeCamera != uniforms.cameras["default"]) {
                uniforms.cameras["default"]->setWorldUp(uniforms.activeCamera->getWorldUp());
                uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
                uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
                uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
                uniforms.cameras["default"]->bFlipped = uniforms.activeCamera->bFlipped;
                uniforms.activeCamera = uniforms.cameras["default"];
            }
            uniforms.activeCamera->setFOV( glm::radians(vera::toFloat(values[1])) );
            applyCameraMatrixUniforms(uniforms.activeCamera);
            vera::flagChange();
            return true;
        }
        else {
            std::cout << glm::degrees(uniforms.activeCamera->getFOV()) << std::endl;
            return true;
        }
        return false;
    },
    "camera_fov[,<field_of_view>]", "get or set the camera field of view."));

    _commands.push_back(Command("camera_position", [&](const std::string& _line) {
        if (!uniforms.activeCamera) 
            return false;

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 4) {
            glm::vec3 target = uniforms.activeCamera->getTarget();
            if (uniforms.activeCamera != uniforms.cameras["default"]) {
                uniforms.cameras["default"]->setWorldUp(uniforms.activeCamera->getWorldUp());
                uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
                uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
                uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());

                uniforms.activeCamera = uniforms.cameras["default"];
            }
            uniforms.activeCamera->setPosition( -glm::vec3(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3])));
            uniforms.activeCamera->setTarget(target);
            uniforms.activeCamera->getOrbitAngles(m_camera_azimuth, m_camera_elevation);

            return true;
        }
        else {
            glm::vec3 pos = -uniforms.activeCamera->getPosition();
            std::cout << pos.x << ',' << pos.y << ',' << pos.z << std::endl;
            return true;
        }
        return false;
    },
    "camera_position[,<x>,<y>,<z>]", "get or set the camera position."));


    _commands.push_back(Command("camera_move", [&](const std::string& _line) {
        if (!uniforms.activeCamera) 
            return false;

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 4) {
            if (uniforms.activeCamera != uniforms.cameras["default"]) {
                uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
                uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
                uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
                uniforms.activeCamera = uniforms.cameras["default"];
            }
            uniforms.activeCamera->move(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3]));
            return true;
        }
        return false;
    },
    "camera_move,<x>,<y>,<z>", "move camera camera position."));


    _commands.push_back(Command("camera_look_at", [&](const std::string& _line) {
        if (!uniforms.activeCamera) 
            return false;

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 4) {
            if (uniforms.activeCamera != uniforms.cameras["default"]) {
                uniforms.cameras["default"]->setWorldUp(uniforms.activeCamera->getWorldUp());
                uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
                uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
                uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
                uniforms.activeCamera = uniforms.cameras["default"];
            }
            uniforms.activeCamera->setTarget( glm::vec3(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3])) );
            uniforms.activeCamera->getOrbitAngles(m_camera_azimuth, m_camera_elevation);

            return true;
        }
        else {
            glm::vec3 target = uniforms.activeCamera->getTarget();
            std::cout << target.x << ',' << target.y << ',' << target.z << std::endl;
            return true;
        }
        return false;
    },
    "camera_look_at[,<x>,<y>,<z>]", "point the camera towards the direction of a particular position."));

    _commands.push_back(Command("camera_exposure", [&](const std::string& _line) { 
        if (!uniforms.activeCamera) 
            return false;

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 4) {
            uniforms.activeCamera->setExposure( vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3]));
            return true;
        }
        else {
            std::cout << uniforms.activeCamera->getExposure() << std::endl;
            return true;
        }
        return false;
    },
    "camera_exposure[,<aper.>,<shutter>,<sensit.>]", "get or set the camera exposure values."));

    _commands.push_back(Command("camera", [&](const std::string& _line){
        if (_line == "camera") {
            std::cout << m_camera_id << std::endl;
            return true;
        }

        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() >= 2) {
            const std::string& verb = values[1];

            // --- Camera animations (play until a mouse gesture cancels them).
            // Any combination can be stacked at once, e.g. "camera,arc,45"
            // then "camera,dolly,1,2" arcs and dollies simultaneously; give
            // "off" as the mode's only argument to drop just that one and
            // leave any others stacked on top of it running. ---
            if (verb == "orbit") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_ORBIT].active = false;
                    return true;
                }
                startCameraAnimation(CAM_ORBIT);
                return true;
            }
            else if (verb == "arc") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_ARC].active = false;
                    return true;
                }
                float deg = (values.size() > 2) ? vera::toFloat(values[2]) : 180.0f;
                startCameraAnimation(CAM_ARC, deg);
                return true;
            }
            else if (verb == "dolly") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_DOLLY].active = false;
                    return true;
                }
                // camera,dolly[,<min>,<max>] -- default to a spread around the
                // current distance to the target.
                float d = 1.0f;
                if (uniforms.activeCamera)
                    d = glm::length(uniforms.activeCamera->getPosition() - uniforms.activeCamera->getTarget());
                float mn = (values.size() > 2) ? vera::toFloat(values[2]) : d * 0.5f;
                float mx = (values.size() > 3) ? vera::toFloat(values[3]) : d * 1.5f;
                startCameraAnimation(CAM_DOLLY, mn, mx);
                return true;
            }
            else if (verb == "truck") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_TRUCK].active = false;
                    return true;
                }
                startCameraAnimation(CAM_TRUCK, (values.size() > 2) ? vera::toFloat(values[2]) : 1.0f);
                return true;
            }
            else if (verb == "pedestal") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_PEDESTAL].active = false;
                    return true;
                }
                startCameraAnimation(CAM_PEDESTAL, (values.size() > 2) ? vera::toFloat(values[2]) : 1.0f);
                return true;
            }
            else if (verb == "pan") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_PAN].active = false;
                    return true;
                }
                startCameraAnimation(CAM_PAN, (values.size() > 2) ? vera::toFloat(values[2]) : 60.0f);
                return true;
            }
            else if (verb == "tilt") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_TILT].active = false;
                    return true;
                }
                startCameraAnimation(CAM_TILT, (values.size() > 2) ? vera::toFloat(values[2]) : 60.0f);
                return true;
            }
            else if (verb == "roll") {
                if (values.size() == 3 && values[2] == "off") {
                    m_cam_anims[CAM_ROLL].active = false;
                    return true;
                }
                startCameraAnimation(CAM_ROLL, (values.size() > 2) ? vera::toFloat(values[2]) : 60.0f);
                return true;
            }
            else if (verb == "speed") {
                if (values.size() > 2) {
                    m_cam_anim_speed = vera::toFloat(values[2]);
                    return true;
                }
                std::cout << m_cam_anim_speed << std::endl;
                return true;
            }
            else if (verb == "stop" || verb == "off") {
                // Explicit stop, unlike a mouse gesture, also cancels any
                // pending camera,resume restart. Stops every stacked mode.
                for (int i = 1; i < CAM_ANIM_COUNT; i++) {
                    m_cam_anims[i].active = false;
                    m_cam_anim_paused[i] = false;
                }
                return true;
            }
            else if (verb == "resume") {
                if (values.size() >= 3 && values[2] == "animation") {
                    if (values.size() >= 4) {
                        if (!vera::parseBool(values[3], m_cam_resume_restore))
                            return false;
                        return true;
                    }
                    std::cout << (m_cam_resume_restore ? "true" : "false") << std::endl;
                    return true;
                }
                else if (values.size() > 2) {
                    m_cam_idle_timeout = (values[2] == "off") ? 0.0f : vera::toFloat(values[2]);
                    if (m_cam_idle_timeout <= 0.0f) {
                        for (int i = 1; i < CAM_ANIM_COUNT; i++)
                            m_cam_anim_paused[i] = false;
                    }
                    return true;
                }
                std::cout << m_cam_idle_timeout << std::endl;
                return true;
            }

            // --- Interaction constraints (mouse/touch orbit only; animations
            // started above are unaffected and can move past these limits) ---
            else if (verb == "constrain") {
                if (values.size() == 3 && values[2] == "off") {
                    m_camera_az_constrained = false;
                    m_camera_el_constrained = false;
                    return true;
                }
                else if (values.size() >= 4 && (values[2] == "az" || values[2] == "el")) {
                    bool isAz = values[2] == "az";
                    if (values[3] == "off") {
                        (isAz ? m_camera_az_constrained : m_camera_el_constrained) = false;
                        return true;
                    }
                    else if (values.size() == 4) {
                        // Single angle == total degrees of freedom, centered
                        // on the origin (e.g. "40" means +/-20).
                        float half = vera::toFloat(values[3]) * 0.5f;
                        float mn = -half;
                        float mx = half;
                        if (isAz) {
                            m_camera_az_min = mn;
                            m_camera_az_max = mx;
                            m_camera_az_constrained = true;
                        }
                        else {
                            m_camera_el_min = mn;
                            m_camera_el_max = mx;
                            m_camera_el_constrained = true;
                        }
                        return true;
                    }
                    else if (values.size() >= 5) {
                        float mn = vera::toFloat(values[3]);
                        float mx = vera::toFloat(values[4]);
                        if (isAz) {
                            m_camera_az_min = mn;
                            m_camera_az_max = mx;
                            m_camera_az_constrained = true;
                        }
                        else {
                            m_camera_el_min = mn;
                            m_camera_el_max = mx;
                            m_camera_el_constrained = true;
                        }
                        return true;
                    }
                }
                else if (values.size() == 2) {
                    std::cout << "az: " << (m_camera_az_constrained ? vera::toString(m_camera_az_min) + "," + vera::toString(m_camera_az_max) : std::string("off"))
                               << " el: " << (m_camera_el_constrained ? vera::toString(m_camera_el_min) + "," + vera::toString(m_camera_el_max) : std::string("off"))
                               << std::endl;
                    return true;
                }
                return false;
            }

            // --- Named-camera selection (existing behavior) ---
            else if (verb == "list") {
                uniforms.printCameras();
                return true;
            }
            else if (verb == "default") {
                if (uniforms.cameras.find("default") != uniforms.cameras.end()) {
                    uniforms.activeCamera = uniforms.cameras["default"];
                    return true;
                }
            }
            else if (values.size() == 2 && selectCamera(verb)) {
                return true;
            }
        }
        return false;
    },
    "camera[,<name>|default|list|orbit|off|arc,<deg>|off|dolly,<min>,<max>|off|truck,<d>|off|pedestal,<d>|off|pan,<a>|off|tilt,<a>|off|roll,<a>|off|speed,<n>|stop|resume,<sec>|off|resume,animation,<bool>|constrain,az|el,<min>,<max>|<total>|off]", "select the active camera, or play camera animation(s) (until a mouse gesture) -- orbit/arc/dolly/truck/pedestal/pan/tilt/roll can be stacked, e.g. camera,arc,45 then camera,dolly,1,2 arc and dolly simultaneously; give a mode's own ',off' (e.g. camera,dolly,off) to drop just that one and leave the rest running, or camera,stop / camera,off to drop all of them. constrain,<az|el>,<min>,<max> (or constrain,<az|el>,<total>, i.e. +/-total/2) limits orbiting -- both mouse/touch drag and orbit/arc animation -- to that many degrees from this camera's original facing (constrain,off or constrain,<az|el>,off clears). resume,<sec> auto-restarts whatever animation(s) a mouse gesture interrupted this many idle seconds ago (resume,off disables). resume,animation,true makes that restart ease back to the pose the camera had right before the interrupting mouse gesture and continue each animation's phase from where it paused, instead of jumping to the current pose and restarting from scratch (resume,animation,false restores the default; disabled by default)."));

    _commands.push_back(Command("stream", [&](const std::string& _line) { 
        std::vector<std::string> values = vera::split(_line,',');

        if (values.size() == 3) {
            if ( values[2] == "play") {
                uniforms.setStreamPlay( values[1] );
                return true;
            }
            else if ( values[2] == "stop") {
                uniforms.setStreamStop( values[1] );
                return true;
            }
            else if ( values[2] == "restart") {
                uniforms.setStreamRestart( values[1] );
                return true;
            }
            else if ( values[2] == "speed") {
                std::cout << uniforms.getStreamSpeed( values[1] ) << std::endl;
                return true;
            }
            else if ( values[2] == "time") {
                std::cout << uniforms.getStreamTime( values[1] ) << std::endl;
                return true;
            }
            else if ( values[2] == "pct") {
                std::cout << uniforms.getStreamPct( values[1] ) << std::endl;
                return true;
            }
        }
        else if (values.size() == 4) {
            if ( values[2] == "speed") {
                uniforms.setStreamSpeed( values[1], vera::toFloat(values[3]) );
                return true;
            }
            else if ( values[2] == "time") {
                uniforms.setStreamTime( values[1], vera::toFloat(values[3]) );
                return true;
            }
            else if ( values[2] == "pct") {
                uniforms.setStreamPct( values[1], vera::toFloat(values[3]) );
                return true;
            }
        }

        return false;
    },
    "stream,<uniform_name>,stop|play|speed|time[,<value>]", "play/stop or change speed or time of a specific stream"));

    _commands.push_back(Command("streams", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');

        if (_line == "streams") {
            uniforms.printStreams();
            return true;
        }

        else if (values.size() == 2) {
            if ( values[1] == "stop") {
                uniforms.setStreamsStop();
                return true;
            }
            else if ( values[1] == "play") {
                uniforms.setStreamsPlay();
                return true;
            }
            else if ( values[1] == "restart") {
                uniforms.setStreamsRestart();
                return true;
            }
        }
        else if (values.size() == 3) {
            if ( values[1] == "speed") {
                uniforms.setStreamsSpeed( vera::toFloat(values[2]) );
                return true;
            }
            else if ( values[1] == "time") {
                uniforms.setStreamsTime( vera::toFloat(values[2]) );
                return true;
            }
            else if ( values[1] == "pct") {
                uniforms.setStreamsPct( vera::toFloat(values[2]) );
                return true;
            }
            else if ( values[1] == "frame") {
                uniforms.setStreamsStop();
                int frame = vera::toInt(values[2]);
                uniforms.setStreamsFrame( frame );
                addDefine("STREAMS_FRAME", values[2]);
                return true;
            }
            else if ( values[1] == "prevs") {
                int prevs = vera::toInt(values[2]);

                if (prevs == 0) {
                    uniforms.setStreamsPrevs( 0 );
                    delDefine("STREAMS_PREVS");
                }
                else {
                    uniforms.setStreamsPrevs( vera::toInt(values[2]) );
                    addDefine("STREAMS_PREVS", values[2]);
                }
                return true;
            }
        }

        return false;
    },
    "streams[,stop|play|restart|frame|speed|prevs[,<value>]]", "print all streams or get/set streams speed and previous frames"));

    _commands.push_back(Command("models", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');

        if (_line == "models") {
            uniforms.printModels();
            return true;
        }
        else if (values.size() == 2) {
            if ( values[1] == "clear") {
                uniforms.clearModels();
                m_geom_models.clear();
                m_sceneRender.clearModelGroups();
                m_sceneRender.clearScene();
                return true;
            }
            // Forget every `model,<name>,...` property (transforms back to identity)
            else if ( values[1] == "reset") {
                m_sceneRender.resetModelProps(uniforms);
                return true;
            }
        }
        
        return false;
    },
    "models[,clear|reset]", "print all models, clear (unload) them all, or reset every model's transform/defines/flags."));

    _commands.push_back(Command("generate_sdf", [&](const std::string& _line) { 
        if (hasGeometry()) {
            std::vector<std::string> values = vera::split(_line,',');
            float padding = 0.01f;
            if (values.size() > 1)
                padding = vera::toFloat(values[1]);

            for (vera::ModelsMap::iterator it = uniforms.models.begin(); it != uniforms.models.end(); ++it) {
                std::string name = "u_" + it->first + "Sdf";
                addDefine("MODEL_SDF_TEXTURE", name );

                clock_t start, end;
                start = clock();

                vera::Mesh mesh = it->second->mesh;
                mesh.setMaterial(it->second->mesh.getMaterial());
                vera::center(mesh);
                
                std::vector<vera::Triangle> tris = mesh.getTriangles();
                vera::BVH acc(tris, vera::SPLIT_MIDPOINT );
                acc.square();

                // // Calculate scale difference between model and SDF
                // vera::BoundingBox bbox  = it->second->getBoundingBox();
                // float area = bbox.getArea();
                // glm::vec3   bdiagonal   = bbox.getDiagonal();
                // float       max_dist    = glm::length(bdiagonal);
                // bbox.expand( (max_dist*max_dist) * padding );
                // it->second->addDefine("MODEL_SDF_SCALE", vera::toString(2.0f-bbox.getArea()/area) );

                int voxel_resolution_lod_0  = std::pow(2, 2);
                glm::vec3   bdiagonal       = acc.getDiagonal();
                float       max_dist        = glm::length(bdiagonal);
                acc.expand( (max_dist*max_dist) * padding );

                std::vector<vera::Image> current_lod;
                for (int z = 0; z < voxel_resolution_lod_0; z++)
                    current_lod.push_back( vera::toSdfLayer( &acc, voxel_resolution_lod_0, z) );
                
                uniforms.loadMutex.lock();
                uniforms.loadQueue[ name ] = packSprite(current_lod);
                uniforms.loadMutex.unlock();
                addDefine("MODEL_SDF_VOXEL_RESOLUTION", vera::toString(voxel_resolution_lod_0) + ".0" );
                addDefine("MODEL_SDF_TEXTURE_RESOLUTION", "vec2(" + vera::toString( uniforms.loadQueue[ name ].getWidth() ) + ".0)" );

                size_t lod_total = 4;
                for (int l = 1; l < lod_total; l++) {
                    std::vector<vera::Image> new_lod = vera::scaleSprite(current_lod, 4);
                    uniforms.loadMutex.lock();
                    uniforms.loadQueue[ name ] = vera::packSprite(new_lod);
                    uniforms.loadMutex.unlock();
                    addDefine("MODEL_SDF_VOXEL_RESOLUTION", vera::toString(new_lod.size()) + ".0" );
                    addDefine("MODEL_SDF_TEXTURE_RESOLUTION", "vec2(" + vera::toString( uniforms.loadQueue[ name ].getWidth() ) + ".0)" );

                    if (l < (lod_total-1)) {
                        for (int z = 0; z < new_lod.size(); z++) {
                            new_lod[z] = vera::toSdfLayer( &acc, new_lod.size(), z);
                            console_draw_pct( float(z) / float(new_lod.size() - 1) );
                            uniforms.loadMutex.lock();
                            uniforms.loadQueue[ name ] = vera::packSprite(new_lod);
                            uniforms.loadMutex.unlock();
                        }
                    }
                    
                    current_lod = new_lod;
                }

                end = clock();
                double duration_sec = double(end-start)/CLOCKS_PER_SEC;
                std::cout << "Took " << duration_sec << "secs" << std::endl;
            }

            return true;
        }
        return false;
    },
    "generate_sdf[,padding[,resolution]]", "create an 3D SDF texture of loaded models, default padding = 0.01, resolution = 6"));


    #if defined(SUPPORT_MULTITHREAD_RECORDING)
    _commands.push_back(Command("max_mem_in_queue", [&](const std::string & line) {
        std::vector<std::string> values = vera::split(line,',');
        if (values.size() == 2) {
            m_max_mem_in_queue = std::stoll(values[1]);
        }
        else {
            std::cout << m_max_mem_in_queue.load() << std::endl;
        }
        return true;
    }, "max_mem_in_queue[,<bytes>]", "set the maximum amount of memory used by a queue to export images to disk"));
    #endif

    if (vert_index != -1 || hasGeometry()) {
        m_sceneRender.commandsInit(_commands, uniforms);
        m_sceneRender.uniformsInit(uniforms);
    }
}

void GlslViewer::loadAssets(WatchFileList &_files) {
    // LOAD SHACER 
    // -----------------------------------------------
    if (frag_index != -1) {
        // If there is a Fragment shader load it
        m_frag_source = "";
        m_frag_dependencies.clear();

        if ( !vera::loadGlslFrom(_files[frag_index].path, &m_frag_source, include_folders, &m_frag_dependencies, &m_frag_map) )
            return;
        vera::addLygiaNotice(m_frag_source, m_frag_dependencies, &m_frag_map);

        vera::setVersionFromCode(m_frag_source);
    }
    else {
        // If there is no use the default one
        m_frag_map.clear();
        if (!hasGeometry())
            m_frag_source = vera::getDefaultSrc(vera::FRAG_DEFAULT);
        else {
            std::string defaultFrag = vera::getDefaultSrc(vera::FRAG_DEFAULT_SCENE);
            m_frag_source = vera::resolveGlsl(defaultFrag, include_folders, &m_frag_dependencies, &m_frag_map, "<default.frag>");
            // there is no need to track default dependencies because they won't change, also may come from memory and not from file
            m_frag_dependencies.clear();
        }
    }

    if (vert_index != -1) {
        // If there is a Vertex shader load it
        m_vert_source = "";
        m_vert_dependencies.clear();
        vera::loadGlslFrom(_files[vert_index].path, &m_vert_source, include_folders, &m_vert_dependencies, &m_vert_map);
        vera::addLygiaNotice(m_vert_source, m_vert_dependencies, &m_vert_map);
    }
    else {
        // If there is no use the default one
        m_vert_map.clear();
        if (!hasGeometry()) {
            m_vert_source = vera::getDefaultSrc(vera::VERT_DEFAULT);
        }
        else {
            std::string defaultVert = vera::getDefaultSrc(vera::VERT_DEFAULT_SCENE);
            m_vert_source = vera::resolveGlsl(defaultVert, include_folders, &m_vert_dependencies, &m_vert_map, "<default.vert>");
            // there is no need to track default dependencies because they won't change, also may come from memory and not from file
            m_vert_dependencies.clear();
        }
    }

    // purge all dependecies that are not present in the file system
    for (int i = 0; i < m_frag_dependencies.size(); i++) {
        if (!vera::urlExists( m_frag_dependencies[i] )) {
            m_frag_dependencies.erase( m_frag_dependencies.begin() + i);
        }
    }
    
    for (int i = 0; i < m_vert_dependencies.size(); i++) {  
        if (!vera::urlExists( m_vert_dependencies[i] )) {
            m_vert_dependencies.erase( m_vert_dependencies.begin() + i);
        }
    }

    // LOAD GEOMETRY
    // -----------------------------------------------
    // This auto-fit always targets the interactive "default" camera, never
    // whatever uniforms.activeCamera happens to be. loadAssets() isn't only
    // called once at startup (when activeCamera is guaranteed to still be
    // "default") -- the WASM loadAsset() API (main.cpp's loadFile()) reruns
    // the whole function once per geometry file added, and by the second
    // call activeCamera may already be a raw per-view camera selected from a
    // loaded camera.csv (see selectCamera() below). setTarget()/orbit() both
    // mutate the camera in place, so aiming them at that pristine object
    // would silently overwrite its true recorded pose with this generic
    // bounding-box fit -- exactly the bug that made a multi-geometry export
    // (e.g. splat_strokes + lines) render with the camera at the wrong
    // distance in the browser while the native single-call path (and thus
    // make_poster) stayed correct. Mirrors the same guard already used in
    // startCameraAnimation().
    vera::Camera* fitCamera = uniforms.cameras["default"];
    if (hasGeometry()) {
        // Load every geometry file, namespacing each by its own prefix so a mix
        // of meshes, point clouds and splats can coexist in the same scene.
        bool anySplat = false;
        for (size_t i = 0; i < geom_indices.size(); i++) {
            const std::string& path = _files[ geom_indices[i] ].path;
            loadGeometryFile(path, geometryName(_files[ geom_indices[i] ]));
            if (vera::getExt(path) == "splat" || vera::getExt(path) == "SPLAT")
                anySplat = true;
        }

        m_sceneRender.loadScene(uniforms);
        fitCamera->setTarget(m_sceneRender.getCenter());

        // Splats look better a bit closer; if any splat is present bias in.
        float dist = fitDistance(fitCamera, m_sceneRender.getArea() * (anySplat ? 1.5 : 2.0));
        fitCamera->orbit(m_camera_azimuth, m_camera_elevation, dist);
    }
    else {
        m_canvas_shader.addDefine("MODEL_VERTEX_TEXCOORD", "v_texcoord");
        fitCamera->orbit(m_camera_azimuth, m_camera_elevation, 2.0);
    }
    uniforms.activeCamera = fitCamera;

    // If a COLMAP scene was loaded (camera.csv), look through its first
    // camera by default instead of the auto-fit view above. selectCamera()
    // is a no-op (returns false) if no camera "0" was loaded. Instant (not
    // animated) -- there's no previous camera pose to transition from yet.
    selectCamera("0", false);

    // FINISH SCENE SETUP
    // -------------------------------------------------
    uniforms.activeCamera->setViewport(vera::getWindowWidth(), vera::getWindowHeight());
    
    if (lenticular.size() > 0)
        vera::setLenticularProperties(lenticular);

    if (quilt_resolution >= 0) {
        vera::setQuiltProperties(quilt_resolution);
        addDefine("QUILT", vera::toString(quilt_resolution));
        addDefine("QUILT_WIDTH", vera::toString( vera::getQuiltWidth() ));
        addDefine("QUILT_HEIGHT", vera::toString( vera::getQuiltHeight() ));
        addDefine("QUILT_COLUMNS", vera::toString( vera::getQuiltColumns() ));
        addDefine("QUILT_ROWS", vera::toString( vera::getQuiltRows() ));
        addDefine("QUILT_TOTALVIEWS", vera::toString( vera::getQuiltTotalViews() ));

        uniforms.activeCamera->setFOV(glm::radians(14.0f));
        uniforms.activeCamera->setProjection(vera::ProjectionType::PERSPECTIVE_VIRTUAL_OFFSET);
        // uniforms.activeCamera->setClipping(0.01, 100.0);

        if (hasGeometry())
            uniforms.activeCamera->orbit(m_camera_azimuth, m_camera_elevation, m_sceneRender.getArea() * 8.5);

        if (lenticular.size() == 0) {
            if (quilt_tile >= 0) {
                vera::setWindowSize(vera::getQuiltWidth()/vera::getQuiltColumns(), 
                                    vera::getQuiltHeight()/vera::getQuiltRows());
            }
            else
                vera::setWindowSize(vera::getQuiltWidth(), vera::getQuiltHeight());
        }
    }

    // Prepare viewport
    vera::setDepthTest(false);
    glFrontFace(GL_CCW);

    // Turn on Alpha blending
    // glEnable(GL_BLEND);
    // glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_DST_ALPHA);
    vera::blendMode(vera::BLEND_ALPHA);

    // Clear the background
    vera::clear(0.0f);

    addDefine("GLSLVIEWER", vera::toString(GLSLVIEWER_VERSION_MAJOR) + vera::toString(GLSLVIEWER_VERSION_MINOR) + vera::toString(GLSLVIEWER_VERSION_PATCH) );
    if (uniforms.activeCubemap) {
        addDefine("SCENE_SH_ARRAY", "u_SH");
        addDefine("SCENE_CUBEMAP", "u_cubeMap");
    }

    if (uniforms.models.size() > 0 ) {
        float area = getSceneRender().getArea();
        const bool colmap = uniforms.isColmapFrame();

        // A COLMAP scene (loaded from a camera.csv, regardless of whether the
        // geometry is a point cloud, mesh or splat) lives in a frame whose "up"
        // is inverted relative to OpenGL's +Y (the COLMAP->GL conversion negates
        // Y/Z). Left unflipped, the environment map is upside down -- so mirror
        // the sky/environment into that frame. This is independent of lighting.
        if (colmap) {
            uniforms.setSkyFlip(true);

            // Re-flip an already-loaded environment cubemap to match (cubemaps
            // load vertically flipped by default; reload with the opposite).
            if (uniforms.activeCubemap && !uniforms.activeCubemap->getFilePath().empty())
                uniforms.activeCubemap->load(uniforms.activeCubemap->getFilePath(), false);
        }

        // Only place a default sun if the scene didn't bring its own lights: a
        // glTF with KHR_lights_punctual supplies its own (u_light, u_light1, ...)
        // and overriding them here would fight the authored lighting.
        if (!uniforms.haveLights())
            uniforms.setSunPosition( colmap ? glm::vec3(0.0, -area*10.0, -area*10.0)
                                            : glm::vec3(0.0,  area*10.0,  area*10.0) );
    }

    // LOAD SHADERS
    resetShaders( _files );
    vera::flagChange();
}

void GlslViewer::loadModel(vera::Model* _model) {
    _model->setShader(m_frag_source, m_vert_source);

    uniforms.models[_model->getName()] = _model;
    m_sceneRender.loadScene(uniforms);
    uniforms.activeCamera->orbit(m_camera_azimuth, m_camera_elevation, fitDistance(uniforms.activeCamera, m_sceneRender.getArea() * 2.0));
    vera::flagChange();
}

std::vector<std::string> GlslViewer::loadGeometryFile(const std::string& _path, const std::string& _name) {
    // Drop exactly the models this name loaded last time
    std::map<std::string, std::vector<std::string> >::iterator old = m_geom_models.find(_name);
    if (old != m_geom_models.end()) {
        for (size_t i = 0; i < old->second.size(); i++) {
            vera::ModelsMap::iterator it = uniforms.models.find(old->second[i]);
            if (it != uniforms.models.end()) {
                delete it->second;
                uniforms.models.erase(it);
            }
        }
        m_geom_models.erase(old);
    }

    std::set<std::string> before;
    for (vera::ModelsMap::iterator it = uniforms.models.begin(); it != uniforms.models.end(); ++it)
        before.insert(it->first);

    uniforms.load(_path, verbose, _name);

    std::vector<std::string> keys;
    for (vera::ModelsMap::iterator it = uniforms.models.begin(); it != uniforms.models.end(); ++it) {
        if (before.count(it->first))
            continue;
        keys.push_back(it->first);
        // Defines set before this model existed (-D, define,...) still apply to it
        for (vera::DefinesMap_cit d = m_global_defines.begin(); d != m_global_defines.end(); ++d)
            it->second->addDefine(d->first, d->second);
    }
    m_geom_models[_name] = keys;
    m_sceneRender.setModelGroup(_name, keys);
    return keys;
}

// Drain m_geom_reload_queue: reload only the models of each queued file
// (by its name), then recompute scene bounds and re-apply the current
// shaders/defines to all models. Render thread only.
void GlslViewer::processGeometryReloads() {
    std::vector<GeomReload> geomReloads;
    {
        std::lock_guard<std::mutex> lock(m_geom_reload_mutex);
        geomReloads.swap(m_geom_reload_queue);
    }
    if (geomReloads.empty())
        return;

    for (size_t i = 0; i < geomReloads.size(); i++)
        loadGeometryFile(geomReloads[i].path, geomReloads[i].name);

    m_sceneRender.loadScene(uniforms);
    m_sceneRender.setShaders(uniforms, m_frag_source, m_vert_source);
    addDefine("LIGHT_SHADOWMAP", "u_lightShadowMap");
    #if defined(PLATFORM_RPI)
    addDefine("LIGHT_SHADOWMAP_SIZE", "512.0");
    #else
    addDefine("LIGHT_SHADOWMAP_SIZE", "2048.0");
    #endif

    vera::flagChange();
    uniforms.flagChange();
    m_geom_pending -= (int)geomReloads.size();
}

void GlslViewer::waitForGeometry(float _timeoutSec) {
    if (std::this_thread::get_id() == m_render_thread.load())
        return;
    const auto start = std::chrono::steady_clock::now();
    auto timedOut = [&]() {
        float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
        if (elapsed > _timeoutSec) {
            std::cerr << "Warning: timed out waiting for geometry to load" << std::endl;
            return true;
        }
        return false;
    };
    while (m_geom_pending.load() > 0) {
        vera::flagChange();     // make sure the render loop doesn't idle-skip renderPrep()
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (timedOut()) return;
    }
    // The frame the load happened in renders before the reloaded shaders draw
    // anything (it comes out blank), so let two whole frames go by: a command
    // right after the load (screenshot, record) then sees the new models.
    const unsigned long target = m_frames_done.load() + 2;
    while (m_frames_done.load() < target) {
        vera::flagChange();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (timedOut()) return;
    }
}

bool GlslViewer::addGeometry(WatchFileList& _files, const std::string& _path, const std::string& _name) {
    struct stat st;
    if (stat(_path.c_str(), &st) != 0) {
        std::cerr << "Error: can't load geometry " << _path << std::endl;
        return false;
    }

    const std::string name = vera::toLower( vera::toUnderscore( vera::purifyString(_name) ) );
    if (name.empty())
        return false;

    // Re-point an existing entry with this name, or add a new one
    int index = -1;
    for (size_t i = 0; i < geom_indices.size(); i++)
        if (geometryName(_files[ geom_indices[i] ]) == name) {
            index = geom_indices[i];
            break;
        }

    if (index == -1) {
        WatchFile file;
        file.type = GEOMETRY;
        file.path = _path;
        file.lastChange = st.st_mtime;
        file.vFlip = false;
        file.name = name;
        _files.push_back(file);
        index = _files.size() - 1;
        geom_indices.push_back(index);
        if (geom_index == -1)
            geom_index = index;
    }
    else {
        _files[index].path = _path;
        _files[index].name = name;
        _files[index].lastChange = st.st_mtime;
    }

    // GL work happens on the render thread (renderPrep). If we already are on
    // it (WASM: commands run in the main loop) load right away, so the next
    // command already sees the new models; otherwise the caller can block on
    // waitForGeometry() for the same guarantee.
    {
        std::lock_guard<std::mutex> lock(m_geom_reload_mutex);
        m_geom_reload_queue.push_back({_path, name});
        m_geom_pending++;
    }
    if (m_initialized && std::this_thread::get_id() == m_render_thread.load())
        processGeometryReloads();
    vera::flagChange();
    return true;
}

void GlslViewer::addDefine(const std::string &_define, const std::string &_value) {
    m_global_defines[ vera::toUpper( vera::toUnderscore( vera::purifyString(_define) ) ) ] = _value;

    for (int i = 0; i < m_buffers_total; i++)
        if (i < m_buffers_shaders.size())
            m_buffers_shaders[i].addDefine(_define, _value);

    for (int i = 0; i < m_doubleBuffers_total; i++)
        if (i < m_doubleBuffers_shaders.size())
            m_doubleBuffers_shaders[i].addDefine(_define, _value);

    if (uniforms.models.size() > 0) {
        uniforms.addDefine(_define, _value);
        m_sceneRender.addDefine(_define, _value);
    }
    else
        m_canvas_shader.addDefine(_define, _value);

    m_postprocessing_shader.addDefine(_define, _value);
    vera::flagChange();
}

void GlslViewer::delDefine(const std::string &_define) {
    m_global_defines.erase( vera::toUpper( vera::toUnderscore( vera::purifyString(_define) ) ) );

    for (int i = 0; i < m_buffers_total; i++)
        if (i < m_buffers_shaders.size())
            m_buffers_shaders[i].delDefine(_define);

    for (int i = 0; i < m_doubleBuffers_total; i++)
        if (i < m_doubleBuffers_shaders.size())
            m_doubleBuffers_shaders[i].delDefine(_define);

    if (uniforms.models.size() > 0) {
        uniforms.delDefine(_define);
        m_sceneRender.delDefine(_define);
    }
    else
        m_canvas_shader.delDefine(_define);

    m_postprocessing_shader.delDefine(_define);
    vera::flagChange();
}

// ------------------------------------------------------------------------- GET

bool GlslViewer::isReady() {
    return m_initialized;
}

// Orbit distance that frames the scene at the same on-screen size whatever the
// camera's FOV. _legacyDist is calibrated for the ~58.31 deg vertical FOV the
// camera used to have by default, so framing is unchanged from earlier versions.
float GlslViewer::fitDistance(const vera::Camera* _cam, float _legacyDist) const {
    const float legacyTanHalfFov = 0.5577f; // tan(0.5 * 58.31 deg)
    float fov = _cam ? _cam->getFOV() : 0.0f;
    if (fov <= 0.0f || fov >= 3.1f)
        return _legacyDist;
    return _legacyDist * legacyTanHalfFov / std::tan(fov * 0.5f);
}

bool GlslViewer::haveChange() { 
    return  vera::haveChanged() ||
            uniforms.haveChange() ||
            isRecording() ||
            screenshotPending();
}

void GlslViewer::requestScreenshot(const std::string& _file, const std::string& _target) {
    std::lock_guard<std::mutex> lock(m_screenshotMutex);
    m_screenshotRequest = _file;
    m_screenshotTargetRequest = _target;
}

static bool passIndex(const std::string& _name, const std::string& _prefix, size_t& _index) {
    if (_name.size() <= _prefix.size() || _name.compare(0, _prefix.size(), _prefix) != 0)
        return false;
    for (size_t i = _prefix.size(); i < _name.size(); i++)
        if (!isdigit((unsigned char)_name[i]))
            return false;
    _index = (size_t)vera::toInt(_name.substr(_prefix.size()));
    return true;
}

vera::Fbo* GlslViewer::getPassFbo(const std::string& _name) {
    std::string name = _name.compare(0, 2, "u_") == 0 ? _name : "u_" + _name;
    size_t i = 0;
    if (passIndex(name, "u_buffer", i))
        return i < uniforms.buffers.size() ? uniforms.buffers[i] : nullptr;
    if (passIndex(name, "u_doubleBuffer", i))
        return i < uniforms.doubleBuffers.size() ? uniforms.doubleBuffers[i]->src : nullptr;
    if (passIndex(name, "u_sceneBuffer", i))
        return i < m_sceneRender.buffersFbo.size() ? m_sceneRender.buffersFbo[i] : nullptr;
    if (name == "u_scene")
        return m_sceneRender.renderFbo.isAllocated() ? &m_sceneRender.renderFbo : nullptr;
    if (name == "u_sceneNormal")
        return m_sceneRender.normalFbo.isAllocated() ? &m_sceneRender.normalFbo : nullptr;
    if (name == "u_scenePosition")
        return m_sceneRender.positionFbo.isAllocated() ? &m_sceneRender.positionFbo : nullptr;
    return nullptr;
}

std::vector<std::string> GlslViewer::getPassNames() {
    std::vector<std::string> names;
    for (size_t i = 0; i < uniforms.buffers.size(); i++)
        names.push_back("u_buffer" + vera::toString(i));
    for (size_t i = 0; i < uniforms.doubleBuffers.size(); i++)
        names.push_back("u_doubleBuffer" + vera::toString(i));
    for (size_t i = 0; i < m_sceneRender.buffersFbo.size(); i++)
        names.push_back("u_sceneBuffer" + vera::toString(i));
    const char* scene[] = { "u_scene", "u_sceneNormal", "u_scenePosition" };
    for (size_t i = 0; i < 3; i++)
        if (getPassFbo(scene[i]))
            names.push_back(scene[i]);
    return names;
}

bool GlslViewer::screenshotPending() {
    std::lock_guard<std::mutex> lock(m_screenshotMutex);
    return screenshotFile != "" || m_screenshotRequest != "";
}

nlohmann::json GlslViewer::shaderErrors(bool _all) const {
    std::hash<std::string> hasher;
    size_t fragHash = hasher(m_frag_source);
    size_t vertHash = hasher(m_vert_source);

    nlohmann::json shaders = nlohmann::json::array();
    size_t errors = 0, warnings = 0;
    for (const vera::ShaderReport& r : vera::getShaderReports(!_all)) {
        nlohmann::json diags = nlohmann::json::array();
        for (const vera::ShaderDiagnostic& d : r.diagnostics) {
            nlohmann::json j;
            j["severity"] = d.error ? "error" : "warning";
            j["stage"] = vera::toString(d.stage);
            j["message"] = d.message;
            if (d.line > 0) j["line"] = d.line;
            if (d.column > 0) j["column"] = d.column;
            if (!d.sourceLine.empty()) j["source"] = d.sourceLine;

            // Map the line of the resolved source back to the original file
            const vera::GlslSourceMap* map = nullptr;
            if (d.stage == vera::SHADER_STAGE_FRAGMENT && r.fragmentHash == fragHash)
                map = &m_frag_map;
            else if (d.stage == vera::SHADER_STAGE_VERTEX && r.vertexHash == vertHash)
                map = &m_vert_map;
            if (map && d.line > 0) {
                vera::GlslSourceLine origin = vera::lookupGlslSourceMap(*map, d.line);
                if (!origin.file.empty()) {
                    j["file"] = origin.file;
                    j["file_line"] = origin.line;
                }
            }
            if (!d.raw.empty()) j["raw"] = d.raw;
            diags.push_back(j);

            if (d.error) errors++;
            else warnings++;
        }

        nlohmann::json sh;
        sh["label"] = r.label.empty() ? "unnamed" : r.label;
        sh["state"] = vera::toString(r.state);
        sh["serial"] = r.serial;
        sh["diagnostics"] = diags;
        shaders.push_back(sh);
    }

    nlohmann::json rta;
    rta["compile_count"] = vera::getShaderCompileCount();
    rta["errors"] = errors;
    rta["warnings"] = warnings;
    rta["shaders"] = shaders;
    return rta;
}

std::string GlslViewer::shaderErrorsToString(const nlohmann::json& _errors) {
    std::stringstream ss;
    for (const nlohmann::json& sh : _errors["shaders"]) {
        ss << "// " << sh["label"].get<std::string>() << ": " << sh["state"].get<std::string>() << std::endl;
        for (const nlohmann::json& d : sh["diagnostics"]) {
            std::string where;
            if (d.contains("file"))
                where = d["file"].get<std::string>() + ":" + vera::toString(d["file_line"].get<int>()) + ": ";
            else if (d.contains("line"))
                where = d["stage"].get<std::string>() + ":" + vera::toString(d["line"].get<int>()) + ": ";
            ss << where << d["severity"].get<std::string>() << ": " << d["message"].get<std::string>() << std::endl;
            if (d.contains("source"))
                ss << "    " << d["source"].get<std::string>() << std::endl;
        }
    }
    ss << "// " << _errors["errors"].get<size_t>() << " error(s), " << _errors["warnings"].get<size_t>() << " warning(s)" << std::endl;
    return ss.str();
}

const vera::GlslSourceMap& GlslViewer::getSourceMap(ShaderType _type) const {
    return (_type == FRAGMENT)? m_frag_map : m_vert_map;
}

const std::string& GlslViewer::getSource(ShaderType _type) const {
    return (_type == FRAGMENT)? m_frag_source : m_vert_source;
}

void GlslViewer::setFrame(size_t _frame) { 
    uniforms.setFrame(_frame);
}

// ------------------------------------------------------------------------- RELOAD SHADER

void GlslViewer::setSource(ShaderType _type, const std::string& _source, const std::string& _pwd) {
    if (_type == FRAGMENT) {
        m_frag_dependencies.clear();
        m_frag_source = vera::resolveGlsl(_source, include_folders, &m_frag_dependencies, &m_frag_map, "<fragment>", _pwd);
    }
    else {
        m_vert_dependencies.clear();
        m_vert_source = vera::resolveGlsl(_source, include_folders, &m_vert_dependencies, &m_vert_map, "<vertex>", _pwd);
    }

    // purge all dependecies that are not present in the file system
    for (int i = 0; i < m_frag_dependencies.size(); i++) {
        if (!vera::urlExists( m_frag_dependencies[i] )) {
            m_frag_dependencies.erase( m_frag_dependencies.begin() + i);
        }
    }
    
    for (int i = 0; i < m_vert_dependencies.size(); i++) {  
        if (!vera::urlExists( m_vert_dependencies[i] )) {
            m_vert_dependencies.erase( m_vert_dependencies.begin() + i);
        }
    }
};

void GlslViewer::resetShaders( WatchFileList &_files ) {
    if (vera::getWindowStyle() != vera::EMBEDDED)
        console_clear();
        
    vera::flagChange();

    // UPDATE scene shaders of models (materials)
    if (uniforms.models.size() > 0) {
        if (verbose)
            std::cout << "Reset 3D scene shaders" << std::endl;

        m_sceneRender.setShaders(uniforms, m_frag_source, m_vert_source);

        addDefine("LIGHT_SHADOWMAP", "u_lightShadowMap");
        #if defined(PLATFORM_RPI)
        addDefine("LIGHT_SHADOWMAP_SIZE", "512.0");
        #else
        addDefine("LIGHT_SHADOWMAP_SIZE", "2048.0");
        #endif
    }
    else {
        if (verbose)
            std::cout << "Reset 2D shaders" << std::endl;

        // Reload the shader
        m_canvas_shader.setDefaultErrorBehaviour(m_error_screen);
        m_canvas_shader.setLabel("main");
        m_canvas_shader.setSource(m_frag_source, m_vert_source);
    }

    // UPDATE shaders dependencies
    {
        // purge all dependecies that are not present in the file system
        for (int i = 0; i < m_frag_dependencies.size(); i++) {
            if (!vera::urlExists( m_frag_dependencies[i] )) {
                m_frag_dependencies.erase( m_frag_dependencies.begin() + i);
            }
        }
        
        for (int i = 0; i < m_vert_dependencies.size(); i++) {  
            if (!vera::urlExists( m_vert_dependencies[i] )) {
                m_vert_dependencies.erase( m_vert_dependencies.begin() + i);
            }
        }

        vera::StringList new_dependencies = vera::mergeLists(m_frag_dependencies, m_vert_dependencies);

        // remove old dependencies
        for (int i = _files.size() - 1; i >= 0; i--)
            if (_files[i].type == GLSL_DEPENDENCY)
                _files.erase( _files.begin() + i);

        // Add new dependencies
        struct stat st;
        for (size_t i = 0; i < new_dependencies.size(); i++) {
            WatchFile file;
            file.type = GLSL_DEPENDENCY;
            file.path = new_dependencies[i];
            stat( file.path.c_str(), &st );
            file.lastChange = st.st_mtime;
            _files.push_back(file);

            if (verbose)
                std::cout << " Watching file " << new_dependencies[i] << " as a dependency " << std::endl;
        }
    }

    // UPDATE uniforms
    uniforms.checkUniforms(m_vert_source, m_frag_source); // Check active native uniforms
    uniforms.flagChange();                                // Flag all user defined uniforms as changed

    // UPDATE Buffers
    m_buffers_total = countBuffers(m_frag_source);
    m_doubleBuffers_total = countDoubleBuffers(m_frag_source);
    m_pyramid_total = countPyramid( m_frag_source );
    m_flood_total = countFlood( m_frag_source );

    // UPDATE Postprocessing
    if (checkPostprocessing( getSource(FRAGMENT) )) {
        // Specific defines for this buffer
        m_postprocessing_shader.addDefine("POSTPROCESSING");
        m_postprocessing_shader.setLabel("postprocessing");
        m_postprocessing_shader.setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
        uniforms.functions["u_scene"].present = true;
        m_postprocessing = true;
    }
    else if (lenticular.size() > 0) {
        m_postprocessing_shader.setSource(vera::getLenticularFragShader(vera::getVersionNumber()), vera::getDefaultSrc(vera::VERT_BILLBOARD));
        uniforms.functions["u_scene"].present = true;
        m_postprocessing = true;
    }
    else if (fxaa) {
        m_postprocessing_shader.setSource(vera::getDefaultSrc(vera::FRAG_FXAA), vera::getDefaultSrc(vera::VERT_BILLBOARD));
        uniforms.functions["u_scene"].present = true;
        m_postprocessing = true;
    }
    else 
        m_postprocessing = false;

    if (vera::getWindowStyle() != vera::EMBEDDED)
        console_refresh();

    // Make sure this runs in main loop
    m_update_buffers = true;
}

// ------------------------------------------------------------------------- UPDATE
void GlslViewer::_updateBuffers() {
    // Update Buffers
    if ( m_buffers_total != int(uniforms.buffers.size())) {
        if (verbose)
            std::cout << "Creating/removing " << uniforms.buffers.size() << " buffers to match " << m_buffers_total << std::endl;

        for (size_t i = 0; i < m_buffers_shaders.size(); i++)
            if (m_buffers_shaders[i].isLoaded())
                m_buffers_shaders[i].detach(GL_FRAGMENT_SHADER | GL_VERTEX_SHADER);

        for (size_t i = 0; i < uniforms.buffers.size(); i++)
            delete uniforms.buffers[i];

        uniforms.buffers.clear();
        m_buffers_shaders.clear();
        if (m_buffers_total > 0)
            m_buffers_shaders.reserve(m_buffers_total);

        for (int i = 0; i < m_buffers_total; i++) {
            // New FBO
            uniforms.buffers.push_back( new vera::Fbo() );
            glm::vec3 size = getBufferSize(m_frag_source, "u_buffer" + vera::toString(i));
            uniforms.buffers[i]->allocate(size.x, size.y, vera::COLOR_FLOAT_TEXTURE);
            uniforms.buffers[i]->scale = size.z;
            
            // New Shader
            m_buffers_shaders.push_back( vera::Shader() );
            m_buffers_shaders[i].addDefine("BUFFER_" + vera::toString(i));
            m_buffers_shaders[i].setLabel("buffer" + vera::toString(i));
            m_buffers_shaders[i].setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
        }
    }
    else
        for (size_t i = 0; i < m_buffers_shaders.size(); i++)
            m_buffers_shaders[i].setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
            
    // Update Double Buffers
    if ( m_doubleBuffers_total != int(uniforms.doubleBuffers.size()) ) {

        if (verbose)
            std::cout << "Creating/removing " << uniforms.doubleBuffers.size() << " double buffers to match " << m_doubleBuffers_total << std::endl;

        for (size_t i = 0; i < m_doubleBuffers_shaders.size(); i++)
            if (m_doubleBuffers_shaders[i].isLoaded())
                m_doubleBuffers_shaders[i].detach(GL_FRAGMENT_SHADER | GL_VERTEX_SHADER);

        for (size_t i = 0; i < uniforms.doubleBuffers.size(); i++)
            delete uniforms.doubleBuffers[i];

        uniforms.doubleBuffers.clear();
        m_doubleBuffers_shaders.clear();
        if (m_doubleBuffers_total > 0)
            m_doubleBuffers_shaders.reserve(m_doubleBuffers_total);

        for (int i = 0; i < m_doubleBuffers_total; i++) {
            // New FBO
            uniforms.doubleBuffers.push_back( new vera::PingPong() );

            glm::vec3 size = getBufferSize(m_frag_source, "u_doubleBuffer" + vera::toString(i));
            uniforms.doubleBuffers[i]->allocate(size.x, size.y, vera::COLOR_FLOAT_TEXTURE);
            uniforms.doubleBuffers[i]->buffer(0).scale = size.z;
            uniforms.doubleBuffers[i]->buffer(1).scale = size.z;
            
            // New Shader
            m_doubleBuffers_shaders.push_back( vera::Shader() );
            m_doubleBuffers_shaders[i].addDefine("DOUBLE_BUFFER_" + vera::toString(i));
            m_doubleBuffers_shaders[i].setLabel("doubleBuffer" + vera::toString(i));
            m_doubleBuffers_shaders[i].setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
        }
    }
    else 
        for (size_t i = 0; i < m_doubleBuffers_shaders.size(); i++)
            m_doubleBuffers_shaders[i].setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));

    // Update PYRAMID buffers
    if ( m_pyramid_total != int(uniforms.pyramids.size()) ) {

        if (verbose)
            std::cout << "Removing " << uniforms.pyramids.size() << " pyramids to create  " << m_pyramid_total << std::endl;

        for (size_t i = 0; i < m_pyramid_subshaders.size(); i++)
            if (m_pyramid_subshaders[i].isLoaded())
                m_pyramid_subshaders[i].detach(GL_FRAGMENT_SHADER | GL_VERTEX_SHADER);        

        uniforms.pyramids.clear();
        m_pyramid_fbos.clear();
        m_pyramid_subshaders.clear();
        if (m_pyramid_total > 0)
            m_pyramid_subshaders.reserve(m_pyramid_total);

        for (int i = 0; i < m_pyramid_total; i++) {
            glm::vec3 size = getBufferSize(m_frag_source, "u_pyramid" + vera::toString(i));

            // Create Subshader
            m_pyramid_subshaders.push_back( vera::Shader() );
            
            // Create Pyramid structure
            uniforms.pyramids.push_back( vera::Pyramid() );
            uniforms.pyramids[i].allocate(size.x, size.y);
            uniforms.pyramids[i].scale = size.z;

            // Create pass function for this pyramid
            uniforms.pyramids[i].pass = [this](vera::Fbo *_target, const vera::Fbo *_tex0, const vera::Fbo *_tex1, int _depth) {
                _target->bind();
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                m_pyramid_shader.use();

                uniforms.feedTo( &m_pyramid_shader );

                m_pyramid_shader.setUniform("u_pyramidDepth", _depth);
                m_pyramid_shader.setUniform("u_pyramidTotalDepth", (int)uniforms.pyramids[0].getDepth());
                m_pyramid_shader.setUniform("u_pyramidUpscaling", _tex1 != NULL);

                m_pyramid_shader.textureIndex = (uniforms.models.size() == 0) ? 1 : 0;
                m_pyramid_shader.setUniformTexture("u_pyramidTex0", _tex0);
                if (_tex1 != NULL)
                    m_pyramid_shader.setUniformTexture("u_pyramidTex1", _tex1);
                m_pyramid_shader.setUniform("u_resolution", ((float)_target->getWidth()), ((float)_target->getHeight()));
                m_pyramid_shader.setUniform("u_pixel", 1.0f/((float)_target->getWidth()), 1.0f/((float)_target->getHeight()));

                vera::billboard()->render( &m_pyramid_shader );
                _target->unbind();
            };

            // Create input FBO
            m_pyramid_fbos.push_back( vera::Fbo() );
            m_pyramid_fbos[i].allocate(size.x, size.y, vera::COLOR_FLOAT_TEXTURE);
            m_pyramid_fbos[i].scale = size.z;
        }
    }

    // Update PYRAMID algo
    if (m_pyramid_total > 0 ) {
        if ( checkPyramidAlgorithm( getSource(FRAGMENT) ) ) {
            m_pyramid_shader.addDefine("PYRAMID_ALGORITHM");
            m_pyramid_shader.setLabel("pyramid");
            m_pyramid_shader.setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
        }
        else
            m_pyramid_shader.setSource(vera::getDefaultSrc(vera::FRAG_POISSONFILL), vera::getDefaultSrc(vera::VERT_BILLBOARD));
    }
    
    // Update PYRAMID subshaders
    for (size_t i = 0; i < m_pyramid_subshaders.size(); i++) {
        m_pyramid_subshaders[i].addDefine("PYRAMID_" + vera::toString(i));
        m_pyramid_subshaders[i].setLabel("pyramid" + vera::toString(i));
        m_pyramid_subshaders[i].setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
    }

    // Update FLOOD Buffers
    if ( m_flood_total != int(uniforms.floods.size()) ) {

        if (verbose)
            std::cout << "Removing " << uniforms.floods.size() << " flood to create " << m_flood_total << std::endl;

        for (size_t i = 0; i < m_flood_subshaders.size(); i++)
            if (m_flood_subshaders[i].isLoaded())
                m_flood_subshaders[i].detach(GL_FRAGMENT_SHADER | GL_VERTEX_SHADER);        

        uniforms.floods.clear();
        m_flood_subshaders.clear();
        if (m_flood_total > 0)
            m_flood_subshaders.reserve(m_flood_total);

        for (int i = 0; i < m_flood_total; i++) {
            glm::vec3 size = getBufferSize(m_frag_source, "u_flood" + vera::toString(i));

            // Create Subshader
            m_flood_subshaders.push_back( vera::Shader() );
            
            // Create Pyramid structure
            uniforms.floods.push_back( vera::Flood() );
            uniforms.floods[i].allocate(size.x, size.y, vera::COLOR_FLOAT_TEXTURE);
            uniforms.floods[i].scale = size.z;

            // Create pass function for this flood
            uniforms.floods[i].pass = [this](vera::Fbo *_dst, const vera::Fbo *_src, int _index) {
                _dst->bind();
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                m_flood_shader.use();

                // uniforms.feedTo( &m_flood_shader, false, false );

                m_flood_shader.setUniform("u_resolution", ((float)_dst->getWidth()), ((float)_dst->getHeight()));
                m_flood_shader.setUniform("u_floodIndex",_index);
                m_flood_shader.setUniform("u_floodTotal", (int)uniforms.floods[0].getTotalIterations());

                m_flood_shader.textureIndex = (uniforms.models.size() == 0) ? 1 : 0;
                m_flood_shader.setUniformTexture("u_floodSrc", _src);

                vera::billboard()->render( &m_flood_shader );
                _dst->unbind();
            };
        }
    }

    if (m_flood_total > 0 ) {
        if ( checkFloodAlgorithm( getSource(FRAGMENT) ) ) {
            m_flood_shader.addDefine("FLOOD_ALGORITHM");
            m_flood_shader.setLabel("flood");
            m_flood_shader.setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
        }
        else
            m_flood_shader.setSource(vera::getDefaultSrc(vera::FRAG_JUMPFLOOD), vera::getDefaultSrc(vera::VERT_BILLBOARD));
    }
    
    for (size_t i = 0; i < m_flood_subshaders.size(); i++) {
        m_flood_subshaders[i].addDefine("FLOOD_" + vera::toString(i));
        m_flood_subshaders[i].setLabel("flood" + vera::toString(i));
        m_flood_subshaders[i].setSource(m_frag_source, vera::getDefaultSrc(vera::VERT_BILLBOARD));
    }

    // Update Postprocessing
    if (m_postprocessing || m_plot == PLOT_RGB || m_plot == PLOT_RED || m_plot == PLOT_GREEN || m_plot == PLOT_BLUE || m_plot == PLOT_LUMA) {
        if (quilt_resolution >= 0)
            m_sceneRender.updateBuffers(uniforms, vera::getQuiltWidth(), vera::getQuiltHeight());
        else 
            m_sceneRender.updateBuffers(uniforms, vera::getWindowWidth(), vera::getWindowHeight());
    }

}

// ------------------------------------------------------------------------- DRAW
void GlslViewer::_renderBuffers() {
    glDisable(GL_BLEND);

    bool reset_viewport = false;
    for (size_t i = 0; i < uniforms.buffers.size(); i++) {
        if (!(uniforms.buffers[i]->enabled || m_update_buffers))
            continue;

        TRACK_BEGIN("render:buffer" + vera::toString(i))

        reset_viewport += uniforms.buffers[i]->scale <= 0.0;

        uniforms.buffers[i]->bind();

        m_buffers_shaders[i].use();
        m_buffers_shaders[i].setUniform("u_model", glm::vec3(1.0f));
        m_buffers_shaders[i].setUniform("u_modelMatrix", glm::mat4(1.0f));
        m_buffers_shaders[i].setUniform("u_viewMatrix", glm::mat4(1.0f));
        m_buffers_shaders[i].setUniform("u_projectionMatrix", glm::mat4(1.0f));

        // Pass textures for the other buffers
        for (size_t j = 0; j < uniforms.buffers.size(); j++)
            if (i != j)
                m_buffers_shaders[i].setUniformTexture("u_buffer" + vera::toString(j), uniforms.buffers[j]  );

        for (size_t j = 0; j < uniforms.doubleBuffers.size(); j++)
            m_buffers_shaders[i].setUniformTexture("u_doubleBuffer" + vera::toString(j), uniforms.doubleBuffers[j]->src );

        for (size_t j = 0; j < uniforms.floods.size(); j++)
            m_buffers_shaders[i].setUniformTexture("u_flood" + vera::toString(j), uniforms.floods[j].dst );

        for (size_t j = 0; j < m_sceneRender.buffersFbo.size(); j++)
            m_buffers_shaders[i].setUniformTexture("u_sceneBuffer" + vera::toString(j), m_sceneRender.buffersFbo[j] );

        // Update uniforms and textures
        uniforms.feedTo( &m_buffers_shaders[i], true, false);

        // feedTo() above just set u_resolution to the WINDOW's size (its
        // only definition, glslViewer.cpp:136-138), but this buffer was just
        // bound to its own (possibly scale != 1.0) resolution -- override
        // with the actual bound size, or gl_FragCoord/u_resolution-style
        // normalized coordinates only reach as far as the buffer's scale
        // fraction instead of the full 0..1 range.
        m_buffers_shaders[i].setUniform("u_resolution", float(uniforms.buffers[i]->getWidth()), float(uniforms.buffers[i]->getHeight()));

        vera::billboard()->render( &m_buffers_shaders[i] );

        uniforms.buffers[i]->unbind();

        TRACK_END("render:buffer" + vera::toString(i))
    }

    for (size_t i = 0; i < uniforms.doubleBuffers.size(); i++) {
        TRACK_BEGIN("render:doubleBuffer" + vera::toString(i))

        reset_viewport += uniforms.doubleBuffers[i]->src->scale <= 0.0;

        uniforms.doubleBuffers[i]->dst->bind();

        m_doubleBuffers_shaders[i].use();

        // Pass textures for the other buffers
        for (size_t j = 0; j < uniforms.buffers.size(); j++)
            m_doubleBuffers_shaders[i].setUniformTexture("u_buffer" + vera::toString(j), uniforms.buffers[j] );

        for (size_t j = 0; j < uniforms.doubleBuffers.size(); j++)
            m_doubleBuffers_shaders[i].setUniformTexture("u_doubleBuffer" + vera::toString(j), uniforms.doubleBuffers[j]->src );

        for (size_t j = 0; j < uniforms.floods.size(); j++)
            m_doubleBuffers_shaders[i].setUniformTexture("u_flood" + vera::toString(j), uniforms.floods[j].dst );

        for (size_t j = 0; j < m_sceneRender.buffersFbo.size(); j++)
            m_doubleBuffers_shaders[i].setUniformTexture("u_sceneBuffer" + vera::toString(j), m_sceneRender.buffersFbo[j] );

        // Update uniforms and textures
        uniforms.feedTo( &m_doubleBuffers_shaders[i], true, false);

        // See the equivalent u_resolution override in the u_buffer loop
        // above -- same fix, this pass's target is dst, not the window.
        m_doubleBuffers_shaders[i].setUniform("u_resolution", float(uniforms.doubleBuffers[i]->dst->getWidth()), float(uniforms.doubleBuffers[i]->dst->getHeight()));

        vera::billboard()->render( &m_doubleBuffers_shaders[i] );
        
        uniforms.doubleBuffers[i]->dst->unbind();
        uniforms.doubleBuffers[i]->swap();

        TRACK_END("render:doubleBuffer" + vera::toString(i))
    }

    for (size_t i = 0; i < m_pyramid_subshaders.size(); i++) {
        TRACK_BEGIN("render:pyramid" + vera::toString(i))

        reset_viewport += m_pyramid_fbos[i].scale <= 0.0;

        m_pyramid_fbos[i].bind();
        m_pyramid_subshaders[i].use();

        // Clear the background
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // Update uniforms and textures
        uniforms.feedTo( &m_pyramid_subshaders[i], true, true );

        // See the equivalent u_resolution override in the u_buffer loop
        // above -- same fix, this pass's target is m_pyramid_fbos[i].
        m_pyramid_subshaders[i].setUniform("u_resolution", float(m_pyramid_fbos[i].getWidth()), float(m_pyramid_fbos[i].getHeight()));

        for (size_t j = 0; j < m_sceneRender.buffersFbo.size(); j++)
            if (m_sceneRender.buffersFbo[j]->isAllocated())
                m_pyramid_subshaders[i].setUniformTexture("u_sceneBuffer" + vera::toString(j), m_sceneRender.buffersFbo[j] );

        vera::billboard()->render( &m_pyramid_subshaders[i] );

        m_pyramid_fbos[i].unbind();

        vera::blendMode(vera::BLEND_ALPHA);
        uniforms.pyramids[i].process(&m_pyramid_fbos[i]);

        TRACK_END("render:pyramid" + vera::toString(i))
    }

    for (size_t i = 0; i < m_flood_subshaders.size(); i++) {
        TRACK_BEGIN("render:flood" + vera::toString(i))

        reset_viewport += uniforms.floods[i].scale <= 0.0;

        uniforms.floods[i].dst->bind();
        m_flood_subshaders[i].use();

        // Clear the background
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        for (size_t j = 0; j < uniforms.buffers.size(); j++)
            m_flood_subshaders[i].setUniformTexture("u_buffer" + vera::toString(j), uniforms.buffers[j] );

        for (size_t j = 0; j < uniforms.doubleBuffers.size(); j++)
            m_flood_subshaders[i].setUniformTexture("u_doubleBuffer" + vera::toString(j), uniforms.doubleBuffers[j]->src );

        for (size_t j = 0; j < uniforms.floods.size(); j++)
            m_flood_subshaders[i].setUniformTexture("u_flood" + vera::toString(j), uniforms.floods[j].src );

        for (size_t j = 0; j < m_sceneRender.buffersFbo.size(); j++)
            if (m_sceneRender.buffersFbo[j]->isAllocated())
                m_flood_subshaders[i].setUniformTexture("u_sceneBuffer" + vera::toString(j), m_sceneRender.buffersFbo[j] );

        // Update uniforms and textures
        uniforms.feedTo( &m_flood_subshaders[i], true, false );

        // See the equivalent u_resolution override in the u_buffer loop
        // above -- same fix, this pass's target is dst, not the window.
        m_flood_subshaders[i].setUniform("u_resolution", float(uniforms.floods[i].dst->getWidth()), float(uniforms.floods[i].dst->getHeight()));

        vera::billboard()->render( &m_flood_subshaders[i] );

        uniforms.floods[i].dst->unbind();

        vera::blendMode(vera::BLEND_ALPHA);
        uniforms.floods[i].process();

        TRACK_END("render:flood" + vera::toString(i))
    }

    #if defined(__EMSCRIPTEN__)
    if (vera::getWebGLVersionNumber() == 1)
        reset_viewport = true;
    #endif

    if (vera::getWindowStyle() != vera::EMBEDDED && reset_viewport)
        glViewport(0.0f, 0.0f, vera::getWindowWidth(), vera::getWindowHeight());
    
    m_update_buffers = false;

    vera::blendMode(vera::BLEND_ALPHA);
}

namespace {
    template<typename uniform_list_t>
    void reload_uniforms(uniform_list_t& unforms_list, std::string filename, bool vFlip) {
        using uniform_t = typename uniform_list_t::value_type;
        auto uniform_iterator = std::find_if(std::begin(unforms_list), std::end(unforms_list)
                            , [&](uniform_t uniform){return filename == uniform.second->getFilePath();});
        if(uniform_iterator != std::end(unforms_list)) {
            std::cout << "Reloading" << filename << std::endl;
            uniform_iterator->second->load(filename, vFlip);
        }
    }
}

void GlslViewer::renderPrep() {
    TRACK_BEGIN("render")

    // Latch a screenshot requested from another thread now, before anything in
    // this frame reads screenshotFile. Setting it mid-frame made the end of the
    // frame blit and read back a record FBO that was never allocated or bound
    // (a black capture, logged by macOS as "texture unloadable").
    {
        std::lock_guard<std::mutex> lock(m_screenshotMutex);
        if (screenshotFile == "" && m_screenshotRequest != "") {
            screenshotFile = m_screenshotRequest;
            screenshotTarget = m_screenshotTargetRequest;
            m_screenshotRequest = "";
            m_screenshotTargetRequest = "";
        }
    }

    updateCameraTransition();
    updateCameraAnimation();

    // UPDATE STREAMING TEXTURES
    // -----------------------------------------------
    if (m_initialized) {
        uniforms.update();
        if (uniforms.loadQueue.size() > 0) {
            uniforms.loadMutex.lock();
            for (ImagesMap::iterator it = uniforms.loadQueue.begin(); it != uniforms.loadQueue.end(); ++it)
                uniforms.addTexture( it->first, it->second );
            uniforms.loadQueue.clear();
            uniforms.loadMutex.unlock();
        }

        // GEOMETRY hot-reload / `model,<name>,load` (deferred so the GL work
        // happens here on the render thread).
        m_render_thread = std::this_thread::get_id();
        processGeometryReloads();

        // IMAGE/CUBEMAP hot-reload (deferred from the file-watcher thread for
        // the same reason as GEOMETRY above: reload_uniforms() makes GL calls).
        std::vector<TexReload> texReloads;
        {
            std::lock_guard<std::mutex> lock(m_tex_reload_mutex);
            texReloads.swap(m_tex_reload_queue);
        }
        for (size_t i = 0; i < texReloads.size(); i++) {
            if (texReloads[i].type == IMAGE)
                reload_uniforms(uniforms.textures, texReloads[i].filename, texReloads[i].vFlip);
            else if (texReloads[i].type == CUBEMAP)
                reload_uniforms(uniforms.cubemaps, texReloads[i].filename, texReloads[i].vFlip);
        }
        if (!texReloads.empty()) {
            vera::flagChange();
            uniforms.flagChange();
        }
    }

    // BUFFERS
    // -----------------------------------------------
    if (m_update_buffers ||
        m_buffers_total != int(uniforms.buffers.size()) ||
        m_doubleBuffers_total != int(uniforms.doubleBuffers.size()) )
        _updateBuffers();
    
    if (uniforms.buffers.size() > 0 || 
        uniforms.doubleBuffers.size() > 0 ||
        m_pyramid_total > 0 ||
        m_flood_total > 0)
        _renderBuffers();

    // RENDER SHADOW MAP
    // -----------------------------------------------
    if (uniforms.models.size() > 0)
        m_sceneRender.renderShadowMap(uniforms);
    
    // MAIN SCENE
    // ----------------------------------------------- < main scene start
    if (screenshotFile != "" || isRecording() )
        if (!m_record_fbo.isAllocated())
            m_record_fbo.allocate(vera::getWindowWidth(), vera::getWindowHeight(), vera::COLOR_TEXTURE_DEPTH_BUFFER);

    if (uniforms.functions["u_sceneNormal"].present)
        m_sceneRender.renderNormalBuffer(uniforms);

    if (uniforms.functions["u_scenePosition"].present)
        m_sceneRender.renderPositionBuffer(uniforms);

    if (m_sceneRender.getBuffersTotal() != 0)
        m_sceneRender.renderBuffers(uniforms);

    if (m_postprocessing || m_plot == PLOT_LUMA || m_plot == PLOT_RGB || m_plot == PLOT_RED || m_plot == PLOT_GREEN || m_plot == PLOT_BLUE ) {
        m_sceneRender.renderFbo.bind();
    }
    else if (screenshotFile != "") {
        if (vera::haveExt(screenshotFile, "png")) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }
        m_record_fbo.bind();
    }
    else if (isRecording())
        m_record_fbo.bind();

    // Clear the background
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void GlslViewer::render() {
    // RENDER CONTENT
    if (uniforms.models.size() == 0) {
        TRACK_BEGIN("render:2D_scene")

        // Load main shader
        m_canvas_shader.use();

        if (quilt_resolution >= 0) {
            vera::renderQuilt([&](const vera::QuiltProperties& quilt, glm::vec4& viewport, int &viewIndex) {

                // set up the camera rotation and position for current view
                uniforms.activeCamera->setVirtualOffset(5.0f, viewIndex, quilt.totalViews);
                uniforms.set("u_tile", float(quilt.columns), float(quilt.rows), float(quilt.totalViews));
                uniforms.set("u_viewport", float(viewport.x), float(viewport.y), float(viewport.z), float(viewport.w));

                // Update Uniforms and textures variables
                uniforms.feedTo( &m_canvas_shader );

                // Pass special uniforms
                m_canvas_shader.setUniform("u_model", glm::vec3(1.0f));
                m_canvas_shader.setUniform("u_modelMatrix", glm::mat4(1.0f));
                m_canvas_shader.setUniform("u_viewMatrix", glm::mat4(1.0f));
                m_canvas_shader.setUniform("u_projectionMatrix", glm::mat4(1.0f));
                m_canvas_shader.setUniform("u_modelViewProjectionMatrix", glm::mat4(1.));
                vera::billboard()->render( &m_canvas_shader );
            }, quilt_tile, true);
        }

        else {
            // Update Uniforms and textures variables
            uniforms.feedTo( &m_canvas_shader );

            // Pass special uniforms
            m_canvas_shader.setUniform("u_model", glm::vec3(1.0f));
            m_canvas_shader.setUniform("u_modelMatrix", glm::mat4(1.0f));
            m_canvas_shader.setUniform("u_viewMatrix", glm::mat4(1.0f));
            m_canvas_shader.setUniform("u_projectionMatrix", glm::mat4(1.0f));
            m_canvas_shader.setUniform("u_modelViewProjectionMatrix", glm::mat4(1.));
            vera::billboard()->render( &m_canvas_shader );
        }

        TRACK_END("render:2D_scene")
    }

    else {
        TRACK_BEGIN("render:3D_scene")
        if (quilt_resolution >= 0) {
            vera::renderQuilt([&](const vera::QuiltProperties& quilt, glm::vec4& viewport, int &viewIndex){

                // set up the camera rotation and position for current view
                uniforms.activeCamera->setVirtualOffset(m_sceneRender.getArea() * 0.75, viewIndex, quilt.totalViews);

                uniforms.set("u_tile", float(quilt.columns), float(quilt.rows), float(quilt.totalViews));
                uniforms.set("u_viewport", float(viewport.x), float(viewport.y), float(viewport.z), float(viewport.w));

                m_sceneRender.render(uniforms);

                if (m_sceneRender.showGrid || m_sceneRender.showAxis || m_sceneRender.showBBoxes)
                    m_sceneRender.renderDebug(uniforms);
            }, quilt_tile, true);
        }

        else {
            m_sceneRender.render(uniforms);
            if (m_sceneRender.showGrid || m_sceneRender.showAxis || m_sceneRender.showBBoxes) {
                m_sceneRender.renderDebug(uniforms);
            }
        }
        TRACK_END("render:3D_scene")
    }
}

void GlslViewer::renderPost() {
    // POST PROCESSING
    if (m_postprocessing) {
        TRACK_BEGIN("render:postprocessing")

        m_sceneRender.renderFbo.unbind();

        if (screenshotFile != "") {
            if (vera::haveExt(screenshotFile, "png")) {
                // Intentional: premultiplied-alpha-style blend so a PNG
                // screenshot can export with a transparent background.
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            }
            else
                vera::blendMode(vera::BLEND_NONE);
            m_record_fbo.bind();
        }
        else {
            // The postprocessing composite writes a complete final pixel,
            // it shouldn't blend with whatever's behind it -- without this,
            // it silently inherits whatever blend mode the 3D scene pass
            // left active (e.g. a gaussian splat's alpha blending), which
            // then double-applies alpha (or worse) to the entire frame.
            vera::blendMode(vera::BLEND_NONE);
            if (isRecording())
                m_record_fbo.bind();
        }

        m_postprocessing_shader.use();
        m_postprocessing_shader.setUniform("u_model", glm::vec3(1.0f));
        m_postprocessing_shader.setUniform("u_modelMatrix", glm::mat4(1.0f));
        m_postprocessing_shader.setUniform("u_viewMatrix", glm::mat4(1.0f));
        m_postprocessing_shader.setUniform("u_projectionMatrix", glm::mat4(1.0f));
        m_postprocessing_shader.setUniform("u_modelViewProjectionMatrix", glm::mat4(1.0f) );//vera::getOrthoMatrix());

        // Update uniforms and textures
        uniforms.feedTo( &m_postprocessing_shader, true, true );

        for (size_t i = 0; i < m_sceneRender.buffersFbo.size(); i++)
            m_postprocessing_shader.setUniformTexture("u_sceneBuffer" + vera::toString(i), m_sceneRender.buffersFbo[i]);//, m_postprocessing_shader.textureIndex++);

        if (lenticular.size() > 0)
            feedLenticularUniforms(m_postprocessing_shader);

        vera::billboard()->render( &m_postprocessing_shader );

        TRACK_END("render:postprocessing")
    }
    else if (m_plot == PLOT_RGB || m_plot == PLOT_RED || m_plot == PLOT_GREEN || m_plot == PLOT_BLUE || m_plot == PLOT_LUMA) {
        m_sceneRender.renderFbo.unbind();

        if (screenshotFile != "") {
            if (vera::haveExt(screenshotFile, "png")) {
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            }
            else
                vera::blendMode(vera::BLEND_NONE);
            m_record_fbo.bind();
        }
        else {
            // Same reasoning as the postprocessing branch above: don't
            // inherit whatever blend mode the 3D scene pass (e.g. a splat)
            // left active for this full-screen composite.
            vera::blendMode(vera::BLEND_NONE);
            if (isRecording())
                m_record_fbo.bind();
        }

        vera::image(m_sceneRender.renderFbo);
    }
        
    if (screenshotFile != "" || isRecording()) {
        m_record_fbo.unbind();

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_DST_ALPHA);

        vera::image(m_record_fbo);
    }

    // The branches above deliberately leave blend mode in a non-standard
    // state (BLEND_NONE for the postprocessing/plot composite, or a custom
    // premultiplied-alpha func for screenshots/recording) -- restore the
    // normal alpha blend mode so renderUI() (debug preview thumbnails,
    // textHighlight() labels, etc.) doesn't inherit it. Without this, the
    // label's translucent background box and antialiased glyph edges both
    // need real alpha blending to actually be visible.
    vera::blendMode(vera::BLEND_ALPHA);

    TRACK_END("render")
    
    if  (vera::getWindowStyle() != vera::EMBEDDED)
        console_uniforms_refresh();

    m_frames_done++;
}


void GlslViewer::renderUI() {
    TRACK_BEGIN("renderUI")

    vera::resetCamera();

    if (m_showTextures || m_showPasses) {
        vera::textSize(14.0f);
        vera::textAngle(0.0);
    }

    // // INPUT TEXTURES
    if (m_showTextures) {

        // Count only the textures we'll actually draw (internal ones whose name
        // starts with '_' are skipped). Scaling off the full map made the shown
        // thumbnails smaller than necessary whenever hidden textures existed.
        int nVisible = 0;
        for (vera::TexturesMap::iterator it = uniforms.textures.begin(); it != uniforms.textures.end(); ++it)
            if (it->first[0] != '_')
                nVisible++;

        if (nVisible > 0) {
            vera::setDepthTest(false);

            TRACK_BEGIN("renderUI:textures")
            float h = (float)(vera::getWindowHeight());

            vera::textAlign(vera::ALIGN_TOP);
            vera::textAlign(vera::ALIGN_LEFT);

            // Vertical space each entry gets: fit all visible entries in the
            // viewport height, but let a few of them grow up to ~1/3 of the
            // height instead of staying tiny (the old rule capped at 1/4 AND
            // then halved it, so a lone texture only used an eighth of the
            // height and labels were unreadable).
            float itemH = fmin(h / (float)nVisible, h * 0.25f);
            float halfH = itemH * 0.5f;

            // Label size tracks the thumbnail height but stays within a
            // readable range no matter how many textures there are.
            float labelPx = fmin(fmax(itemH * 0.18f, 16.0f), 34.0f);

            float yOffset = h;
            for (vera::TexturesMap::iterator it = uniforms.textures.begin(); it != uniforms.textures.end(); it++) {
                // if texture names starts width '_' skip it (internal texture)
                if (it->first[0] == '_')
                    continue;

                // Get texture dimensions
                float texWidth = (float)it->second->getWidth();
                float texHeight = (float)it->second->getHeight();
                float imgAspect = texWidth / texHeight;

                // Half-size for vera::image(); the thumbnail spans itemH tall.
                float drawHeight = halfH;
                float drawWidth = drawHeight * imgAspect;
                yOffset -= drawHeight; // Center of first texture at top of screen

                // Draw texture
                // vera::image() takes a center position and a *half*-size (the
                // billboard quad spans -1..1, scaled by _width/_height), so the
                // left edge lands at x - drawWidth; to align it with the
                // viewport's left border (x = 0) the center must be drawWidth.
                vera::TextureStreamsMap::const_iterator slit = uniforms.streams.find(it->first);
                if ( slit != uniforms.streams.end() )
                    vera::image((vera::TextureStream*)slit->second, drawWidth, yOffset, drawWidth, drawHeight, true);
                else
                    vera::image(it->second, drawWidth, yOffset, drawWidth, drawHeight);

                // Draw label at top-left corner
                // Texture center is at yOffset, so top edge is at yOffset + drawHeight/2
                vera::fill(1.0f, 1.0f, 1.0f, 1.0f); // White text
                vera::textSize(labelPx);
                float labelY = vera::getWindowHeight() - (yOffset + drawHeight); // Position label at top-left corner of texture
                vera::textHighlight(it->first, 0.0f, labelY, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));

                // Move down for next texture: go past bottom + spacing
                yOffset -= drawHeight;
            }
            TRACK_END("renderUI:textures")
        }
    }

    // RESULTING BUFFERS
    if (m_showPasses) {
        vera::setDepthTest(false);
        // textHighlight() below captures whatever fill color is currently
        // set as the label's text color -- don't rely on whatever was left
        // behind by 3D scene rendering/gizmos/a previous frame (that's what
        // made u_doubleBufferX's label invisible while u_scene/u_sceneNormal
        // happened to look fine, only because the shadow-map block further
        // down resets fill to white before THEY draw their labels).
        vera::fill(1.0);
        TRACK_BEGIN("renderUI:buffers")

        // DEBUG BUFFERS
        int nTotal = uniforms.buffers.size();
        nTotal += uniforms.doubleBuffers.size();
        nTotal += uniforms.pyramids.size();
        nTotal += uniforms.floods.size();
        if (uniforms.models.size() > 0 ) {
            nTotal += 1;
            nTotal += uniforms.functions["u_scene"].present;
            nTotal += uniforms.functions["u_sceneDepth"].present;
        }
        nTotal += uniforms.functions["u_sceneNormal"].present;
        nTotal += uniforms.functions["u_scenePosition"].present;
        nTotal += m_sceneRender.getBuffersTotal();

        if (nTotal > 0) {
            float w = (float)(vera::getWindowWidth());
            float h = (float)(vera::getWindowHeight());

            // Use the SAME sizing rule as the input-textures column on the left
            // so a thumbnail here and a thumbnail there come out the same size:
            // fit all entries in the viewport height, capped at ~1/3 height, and
            // work in half-sizes (xStep/yStep) since vera::image() takes a
            // half-size and each entry advances by yStep*2 (== itemH).
            float itemH = fmin(h / (float)nTotal, h * 0.25f);
            float xStep = itemH * 0.5f;
            float yStep = itemH * 0.5f;
            float xOffset = w - xStep;
            float yOffset = h - yStep;

            // Match the textures column's readable, height-proportional labels.
            float labelPx = fmin(fmax(itemH * 0.18f, 16.0f), 34.0f);
            vera::textSize(labelPx);

            vera::textAlign(vera::ALIGN_TOP);
            vera::textAlign(vera::ALIGN_LEFT);

            for (size_t i = 0; i < uniforms.buffers.size(); i++) {
                glm::vec2 offset = glm::vec2(xOffset, yOffset);
                glm::vec2 scale = glm::vec2(yStep);
                scale.x *= ((float)uniforms.buffers[i]->getWidth()/(float)uniforms.buffers[i]->getHeight());
                offset.x += xStep - scale.x;

                vera::image(uniforms.buffers[i], offset.x, offset.y, scale.x, scale.y);
                // Label's left edge must match the image's actual left edge
                // (offset.x - scale.x), not xOffset - scale.x -- those only
                // coincide when scale.x == xStep, i.e. a square thumbnail.
                // Any non-square buffer drifts the label off the border.
                vera::textHighlight("u_buffer" + vera::toString(i), offset.x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));

                yOffset -= yStep * 2.0;
            }

            for (size_t i = 0; i < uniforms.doubleBuffers.size(); i++) {
                glm::vec2 offset = glm::vec2(xOffset, yOffset);
                glm::vec2 scale = glm::vec2(yStep);
                scale.x *= ((float)uniforms.doubleBuffers[i]->src->getWidth()/(float)uniforms.doubleBuffers[i]->src->getHeight());
                offset.x += xStep - scale.x;

                vera::image(uniforms.doubleBuffers[i]->src, offset.x, offset.y, scale.x, scale.y);
                vera::textHighlight("u_doubleBuffer" + vera::toString(i), offset.x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));

                yOffset -= yStep * 2.0;
            }

            for (size_t i = 0; i < uniforms.pyramids.size(); i++) {
                glm::vec2 offset = glm::vec2(xOffset, yOffset);
                glm::vec2 scale = glm::vec2(yStep);
                scale.x *= ((float)uniforms.pyramids[i].getWidth()/(float)uniforms.pyramids[i].getHeight());
                float w = scale.x;
                offset.x += xStep - w;
                for (size_t j = 0; j < uniforms.pyramids[i].getDepth() * 2; j++ ) {

                    if (j < uniforms.pyramids[i].getDepth())
                        vera::image(uniforms.pyramids[i].getResult(j), offset.x, offset.y, scale.x, scale.y);
                    else 
                        vera::image(uniforms.pyramids[i].getResult(j), offset.x + w * 2.0f, offset.y, scale.x, scale.y);

                    offset.x -= scale.x;
                    if (j < uniforms.pyramids[i].getDepth()) {
                        scale *= 0.5;
                        offset.y = yOffset - yStep * 0.5;
                    }
                    else {
                        offset.y = yOffset + yStep * 0.5;
                        scale *= 2.0;
                    }
                    offset.x -= scale.x;

                }

                vera::textHighlight("u_pyramid0" + vera::toString(i), xOffset - scale.x * 2.0, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
                yOffset -= yStep * 2.0;

            }

            for (size_t i = 0; i < uniforms.floods.size(); i++) {
                glm::vec2 offset = glm::vec2(xOffset, yOffset);
                glm::vec2 scale = glm::vec2(yStep);
                scale.x *= ((float)uniforms.floods[i].dst->getWidth()/(float)uniforms.floods[i].dst->getHeight());
                offset.x += xStep - scale.x;

                vera::image(uniforms.floods[i].dst, offset.x, offset.y, scale.x, scale.y);
                vera::textHighlight("u_flood" + vera::toString(i), offset.x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f)  );

                yOffset -= yStep * 2.0;
            }

            if (uniforms.models.size() > 0) {
                vera::fill(0.0);
                for (vera::LightsMap::iterator it = uniforms.lights.begin(); it != uniforms.lights.end(); ++it ) {
                    if ( it->second->getShadowMap()->isAllocated() && it->second->getShadowMap()->getDepthTextureId() ) {
                        vera::imageDepth(it->second->getShadowMap(), xOffset, yOffset, xStep, yStep, it->second->getShadowMapFar(), it->second->getShadowMapNear());
                        std::string name = (uniforms.lights.size() == 1 || it->first == "default") ? "u_light" : "u_" + it->first;
                        vera::textHighlight(name + "ShadowMap", xOffset - xStep, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
                        yOffset -= yStep * 2.0;
                    }
                }
                vera::fill(1.0);
            }

            // Scene-pass FBOs (renderFbo/normalFbo/positionFbo/buffersFbo) are
            // allocated at the viewport's own width/height (see
            // SceneRender::allocateBuffers()), i.e. the window's aspect ratio,
            // not necessarily square. Scale the thumbnail width by each FBO's
            // own aspect (same pattern as the uniforms.buffers[i]/doubleBuffers/
            // pyramids/floods loops above) instead of the old xStep==yStep,
            // which forced every one of these to a square regardless of the
            // window's actual shape.
            if (uniforms.functions["u_scenePosition"].present) {
                glm::vec2 scale(yStep * ((float)m_sceneRender.positionFbo.getWidth() / (float)m_sceneRender.positionFbo.getHeight()), yStep);
                float x = xOffset + xStep - scale.x;
                vera::image(&m_sceneRender.positionFbo, x, yOffset, scale.x, scale.y);
                // Label's left edge = the image's actual left edge (x - scale.x),
                // matching the buffers/doubleBuffers/floods loops above.
                vera::textHighlight("u_scenePosition", x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
                yOffset -= yStep * 2.0;
            }

            if (uniforms.functions["u_sceneNormal"].present) {
                glm::vec2 scale(yStep * ((float)m_sceneRender.normalFbo.getWidth() / (float)m_sceneRender.normalFbo.getHeight()), yStep);
                float x = xOffset + xStep - scale.x;
                vera::image(&m_sceneRender.normalFbo, x, yOffset, scale.x, scale.y);
                vera::textHighlight("u_sceneNormal", x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
                yOffset -= yStep * 2.0;
            }

            for (size_t i = 0; i < m_sceneRender.buffersFbo.size(); i++) {
                glm::vec2 scale(yStep * ((float)m_sceneRender.buffersFbo[i]->getWidth() / (float)m_sceneRender.buffersFbo[i]->getHeight()), yStep);
                float x = xOffset + xStep - scale.x;
                vera::image(m_sceneRender.buffersFbo[i], x, yOffset, scale.x, scale.y);
                vera::textHighlight("u_sceneBuffer" + vera::toString(i), x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
                yOffset -= yStep * 2.0;
            }

            if (uniforms.functions["u_scene"].present) {
                glm::vec2 scale(yStep * ((float)m_sceneRender.renderFbo.getWidth() / (float)m_sceneRender.renderFbo.getHeight()), yStep);
                float x = xOffset + xStep - scale.x;
                vera::image(&m_sceneRender.renderFbo, x, yOffset, scale.x, scale.y);
                vera::textHighlight("u_scene", x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
                yOffset -= yStep * 2.0;
            }

            if (uniforms.functions["u_sceneDepth"].present) {
                glm::vec2 scale(yStep * ((float)m_sceneRender.renderFbo.getWidth() / (float)m_sceneRender.renderFbo.getHeight()), yStep);
                float x = xOffset + xStep - scale.x;
                vera::fill(0.0);
                if (uniforms.activeCamera)
                    vera::imageDepth(&m_sceneRender.renderFbo, x, yOffset, scale.x, scale.y, uniforms.activeCamera->getFarClip(), uniforms.activeCamera->getNearClip());
                // Must come before textHighlight(): it captures the CURRENT
                // fill color as the text's foreground, so leaving it black
                // (set above for imageDepth()) rendered black text on top of
                // its own black semi-transparent background box -- invisible.
                vera::fill(1.0);
                vera::textHighlight("u_sceneDepth", x - scale.x, vera::getWindowHeight() - yOffset - yStep, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
                yOffset -= yStep * 2.0;
            }
        }
        TRACK_END("renderUI:buffers")
    }

    if (m_plot != PLOT_OFF && m_plot_texture ) {
        vera::setDepthTest(false);
        TRACK_BEGIN("renderUI:plot_data")

        float p = vera::pixelDensity();
        float w = 100 * p;
        float h = 30 * p;
        float x = (float)(vera::getWindowWidth()) * 0.5;
        float y = h + 10;

        m_plot_shader.use();
        m_plot_shader.setUniform("u_scale", w, h);
        m_plot_shader.setUniform("u_translate", x, y);
        m_plot_shader.setUniform("u_resolution", (float)vera::getWindowWidth(), (float)vera::getWindowHeight());
        m_plot_shader.setUniform("u_viewport", w, h);
        m_plot_shader.setUniform("u_model", glm::vec3(1.0f));
        m_plot_shader.setUniform("u_modelMatrix", glm::mat4(1.0f));
        m_plot_shader.setUniform("u_viewMatrix", glm::mat4(1.0f));
        m_plot_shader.setUniform("u_projectionMatrix", glm::mat4(1.0f));
        m_plot_shader.setUniform("u_modelViewProjectionMatrix", vera::getOrthoMatrix());
        m_plot_shader.setUniformTexture("u_plotData", m_plot_texture, 0);
        
        vera::billboard()->render(&m_plot_shader);
        TRACK_END("renderUI:plot_data")
    }

    if (cursor && vera::getMouseEntered()) {
        TRACK_BEGIN("renderUI:cursor")
        if (m_cross_vbo == nullptr)
            m_cross_vbo = std::unique_ptr<vera::Vbo>(new vera::Vbo( vera::crossMesh( glm::vec3(0.0f, 0.0f, 0.0f), 10.0f) ));

        vera::Shader* fill = vera::fillShader();
        fill->use();
        fill->setUniform("u_modelViewProjectionMatrix", glm::translate(vera::getOrthoMatrix(), glm::vec3(vera::getMousePositionFlipped(), 0.0f) ) );
        fill->setUniform("u_color", glm::vec4(1.0f));
        m_cross_vbo->render(fill);
        TRACK_END("renderUI:cursor")
    }

    #if !defined(__EMSCRIPTEN__)
    if (frag_index == -1 && vert_index == -1 && !hasGeometry() && vera::getWindowStyle() != vera::EMBEDDED) {
        float w = (float)(vera::getWindowWidth());
        float h = (float)(vera::getWindowHeight());
        float xStep = w * 0.05;
        float yStep = h * 0.05;
        float x = xStep * 2.0f;
        float y = yStep * 3.0f;

        vera::Camera *cam = vera::camera();
        vera::resetCamera();

        vera::fill(0.0f, 0.0f, 0.0f, 0.75f);
        vera::noStroke();
        vera::rect(glm::vec2(w * 0.5f, h * 0.5f), glm::vec2(w - xStep * 2.0f, h - yStep * 2.0f));

        vera::fill(1.0f);

        vera::textAngle(0.0f);
        vera::textAlign(vera::ALIGN_MIDDLE);
        vera::textAlign(vera::ALIGN_CENTER);

        vera::textSize(38.0f);
        vera::text("Drag & Drop", w * 0.5f, h * 0.45f);

        vera::textSize(22.0f);
        vera::text(".vert .frag .ply .lst .obj .gltf .glb .splat", w * 0.5f, h * 0.55f);

        vera::setCamera(cam);
    }
    #endif

    if (help) {
        float w = (float)(vera::getWindowWidth());
        float h = (float)(vera::getWindowHeight());
        float xStep = w * 0.05;
        float yStep = h * 0.05;
        float x = xStep * 2.0f;
        float y = yStep * 3.0f;

        vera::Camera *cam = vera::camera();
        vera::resetCamera();

        vera::fill(0.0f, 0.0f, 0.0f, 0.75f);
        vera::noStroke();
        vera::rect(glm::vec2(w * 0.5f, h * 0.5f), glm::vec2(w - xStep * 2.0f, h - yStep * 2.0f));

        vera::fill(1.0f);
        vera::textAlign(vera::ALIGN_MIDDLE);
        vera::textAlign(vera::ALIGN_LEFT);
        vera::textAngle(0.0f);
        vera::textSize(22.0f);
        yStep = vera::textHeight() * 1.5f;

        if (hasGeometry()) {
            vera::text("a - " + std::string( m_sceneRender.showAxis? "hide" : "show" ) + " axis", x, y);
            y += yStep;
            vera::text("b - " + std::string( m_sceneRender.showBBoxes? "hide" : "show" ) + " bounding boxes", x, y);
            y += yStep;
        }

        vera::text("c - hide/show cursor", x, y);
        y += yStep;

        if (hasGeometry()) {
            vera::text("d - " + std::string( m_sceneRender.dynamicShadows? "disable" : "enable" ) + " dynamic shadows", x, y);
            y += yStep;
            vera::text("f - hide/show floor", x, y);
            y += yStep;
        }
        vera::text("F - " + std::string( vera::isFullscreen() ? "disable" : "enable" ) + " fullscreen", x, y);
        y += yStep;
        if (hasGeometry()) {
            vera::text("g - " + std::string( m_sceneRender.showGrid? "hide" : "show" ) + " grid", x, y);
            y += yStep;
        }

        vera::text("h - " + std::string( help? "hide" : "show" ) + " help", x, y);
        y += yStep;
        vera::text("i - hide/show extra info", x, y);
        y += yStep;
        vera::text("o - open shaders on default editor", x, y);
        y += yStep;
        vera::text("p - hide/show render passes/buffers", x, y);
        y += yStep;

        if (uniforms.streams.size() > 0) {
            vera::text("r - restart stream textures", x, y);
            y += yStep;
        }

        if (hasGeometry()) {
            vera::text("s - hide/show sky", x, y);
            y += yStep;
        }

        vera::text("t - hide/show loaded textures", x, y);
        y += yStep;
        vera::text("v - " + std::string( verbose? "disable" : "enable" ) + " verbose", x, y);
        y += yStep;

        if (uniforms.streams.size() > 0) {
            vera::text("space - start/stop stream textures", x, y);
            y += yStep;
        }
        
        vera::setCamera(cam);
        vera::setDepthTest(false);
    }

    TRACK_END("renderUI")
}

void GlslViewer::renderDone() {
    TRACK_BEGIN("update:post_render")

    // RECORD
    if (isRecording()) {
        onScreenshot( vera::toString( getRecordingCount() , 0, 5, '0') + ".png");
        recordingFrameAdded();
    }
    // SCREENSHOT 
    else if (screenshotFile != "") {
        vera::Fbo* pass = screenshotTarget != "" ? getPassFbo(screenshotTarget) : nullptr;
        if (pass)
            onPassScreenshot(screenshotFile, pass);
        else {
            if (screenshotTarget != "")
                std::cerr << "Can't capture '" << screenshotTarget << "': that render pass doesn't exist" << std::endl;
            onScreenshot(screenshotFile);
        }
        std::lock_guard<std::mutex> lock(m_screenshotMutex);
        screenshotFile = "";
        screenshotTarget = "";
    }

    vera::resetChange();
    uniforms.resetChange();
    m_change_viewport = false;
    m_camera_interaction = false;

    if (m_plot != PLOT_OFF)
        onPlot();

    if (!m_initialized) {
        m_initialized = true;
        vera::updateViewport();
        vera::flagChange();
    }

    TRACK_END("update:post_render")
}

// ------------------------------------------------------------------------- ACTIONS
void GlslViewer::printDependencies(ShaderType _type) const {
    if (_type == FRAGMENT)
        for (size_t i = 0; i < m_frag_dependencies.size(); i++)
            std::cout << m_frag_dependencies[i] << std::endl;
    
    else 
        for (size_t i = 0; i < m_vert_dependencies.size(); i++)
            std::cout << m_vert_dependencies[i] << std::endl;
}

// ------------------------------------------------------------------------- EVENTS

void GlslViewer::onFileChange(WatchFileList &_files, int index) {
    FileType type = _files[index].type;
    std::string filename = _files[index].path;

    const auto reset_shaders = [&](std::string& source, vera::StringList& dependencies, vera::GlslSourceMap& map){
        source = "";
        dependencies.clear();
        if ( vera::loadGlslFrom(filename, &source, include_folders, &dependencies, &map) )
            resetShaders(_files);
    };

    const auto dependency_matches_filename = [&](const vera::StringList& dependencies) {
        return std::any_of(std::begin(dependencies), std::end(dependencies), [&](const std::string& dependency){ return dependency == filename; });
    };

    // IF the change is on a dependency file, re route to the correct shader that need to be reload
    if (type == GLSL_DEPENDENCY) {
        using kv = std::tuple<FileType, std::string>;
        if (dependency_matches_filename(m_frag_dependencies)){
            std::tie(type, filename) = kv{FRAG_SHADER, _files[frag_index].path};
        } else if (dependency_matches_filename(m_vert_dependencies)){
            std::tie(type, filename) = kv{VERT_SHADER, _files[vert_index].path};
        }
    }
    switch(type) {
    case FRAG_SHADER:
        reset_shaders(m_frag_source, m_frag_dependencies, m_frag_map);
        break;
    case VERT_SHADER:
        reset_shaders(m_vert_source, m_vert_dependencies, m_vert_map);
        break;
    case GEOMETRY: {
        // onFileChange runs on the file-watcher thread, which has NO GL context.
        // Reloading geometry creates/destroys VBOs (and possibly material
        // textures), which are GL calls -- doing them here crashes. So just
        // enqueue the path; renderPrep() performs the reload on the render
        // thread. See m_geom_reload_queue.
        // The same path may be loaded several times under different names
        // (`model,<name>,load,<path>`): reload every one of them.
        std::lock_guard<std::mutex> lock(m_geom_reload_mutex);
        for (size_t g = 0; g < geom_indices.size(); g++) {
            const WatchFile& f = _files[ geom_indices[g] ];
            if (f.path != filename)
                continue;
            const std::string name = geometryName(f);
            bool queued = false;
            for (size_t q = 0; q < m_geom_reload_queue.size(); q++)
                if (m_geom_reload_queue[q].path == filename && m_geom_reload_queue[q].name == name)
                    queued = true;
            if (!queued) {
                m_geom_reload_queue.push_back({filename, name});
                m_geom_pending++;
            }
        }
        break;
    }
    case IMAGE:
    case CUBEMAP: {
        // Defer to the render thread (see m_tex_reload_queue): reload_uniforms()
        // calls Texture::load(), which makes GL calls. Doing that here, on the
        // file-watcher thread (no current GL context) and racing the render
        // thread that may be using/deleting the same Texture, corrupts memory.
        std::lock_guard<std::mutex> lock(m_tex_reload_mutex);
        m_tex_reload_queue.push_back({type, filename, _files[index].vFlip});
        break;
    }
    default: //'GLSL_DEPENDENCY' and 'IMAGE_BUMPMAP' not handled in switch
        break;
    }

    vera::flagChange();
    uniforms.flagChange();
}

void GlslViewer::onScroll(float _yoffset) {
    // Manual interaction takes over immediately from any in-flight animated
    // camera transition (see selectCamera()) or camera animation (camera,orbit
    // etc.), rather than fighting it.
    m_camera_transitioning = false;
    m_camera_interaction = true;
    cancelCameraAnimation();

    // Vertical scroll button zooms u_view2d and view3d.
    /* zoomfactor 2^(1/4): 4 scroll wheel clicks to double in size. */
    constexpr float zoomfactor = 1.1892;
    if (_yoffset != 0) {
        float z = pow(zoomfactor, _yoffset);

        // zoom view2d
        glm::vec2 zoom = glm::vec2(z,z);
        glm::vec2 origin = {vera::getWindowWidth()/2, vera::getWindowHeight()/2};
        m_view2d = glm::translate(m_view2d, origin);
        m_view2d = glm::scale(m_view2d, zoom);
        m_view2d = glm::translate(m_view2d, -origin);
        
        vera::flagChange();
    }

    // zoom view3d
    if (uniforms.activeCamera) {
        if (uniforms.activeCamera != uniforms.cameras["default"]) {
            // Note: deliberately NOT copying getTarget() here -- a freshly
            // loaded (e.g. COLMAP) camera never has its own target set (it
            // stays (0,0,0) forever, see addCameras()), so that would stomp
            // the correct target `camera,<id>` already set on "default".
            uniforms.cameras["default"]->setWorldUp(uniforms.activeCamera->getWorldUp());
            uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
            uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
            uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());

            uniforms.activeCamera = uniforms.cameras["default"];
        }

        float currentDistance = glm::length(uniforms.activeCamera->getPosition() - uniforms.activeCamera->getTarget());
        
        currentDistance = glm::max(currentDistance, 0.01f);

        // Logarithmic zoom for better control
        currentDistance *= pow(0.9f, _yoffset);
        
        if (currentDistance < 0.0f) {
            m_camera_azimuth += 180.0f;
        }

        uniforms.activeCamera->orbit(m_camera_azimuth, m_camera_elevation, currentDistance);
    }

}

void GlslViewer::onMouseMove(float _x, float _y) {
    vera::flagChange();
}

void GlslViewer::onMousePress(float _x, float _y, int _button) {
    if (uniforms.activeCamera == nullptr)
        return;

    // Manual interaction takes over immediately from any in-flight animated
    // camera transition (see selectCamera()) or camera animation (camera,orbit
    // etc.), rather than fighting it.
    m_camera_transitioning = false;
    cancelCameraAnimation();

    // Switch to "default" first, exactly like onMouseDrag/onScroll -- so the
    // resync/angle logic below reads and (if needed) adjusts the camera
    // that's actually meant to be interacted with. Without this, a freshly
    // selected named camera (e.g. from a COLMAP camera.csv) has no target of
    // its own (it's never set -- see addCameras()), so getTarget() here
    // would read (0,0,0), and the "resync if drifted" branch below would
    // even call setTarget() directly on that camera, permanently mutating
    // its stored pose to face world origin instead of the model.
    if (uniforms.activeCamera != uniforms.cameras["default"]) {
        uniforms.cameras["default"]->setWorldUp(uniforms.activeCamera->getWorldUp());
        uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
        uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
        uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
        uniforms.activeCamera = uniforms.cameras["default"];
    }

    // Recalculate orbital parameters from current camera state to prevent jumps
    glm::vec3 v = uniforms.activeCamera->getPosition() - uniforms.activeCamera->getTarget();
    float dist = glm::length(v);

    if (dist > 0.001f) {
        // Re-sync target if we drifted (e.g. via WASD fly mode)
        if (glm::dot(glm::normalize(v), uniforms.activeCamera->getZAxis()) < 0.99f) {
            uniforms.activeCamera->setTarget(uniforms.activeCamera->getPosition() - uniforms.activeCamera->getZAxis() * dist);
            v = uniforms.activeCamera->getPosition() - uniforms.activeCamera->getTarget();
        }

        uniforms.activeCamera->getOrbitAngles(m_camera_azimuth, m_camera_elevation);
    }
}

void GlslViewer::onMouseDrag(float _x, float _y, int _button) {
     // If no active camera, do nothing
    if (uniforms.activeCamera == nullptr)
        return;

    // Manual interaction takes over immediately from any in-flight animated
    // camera transition (see selectCamera()) or camera animation (camera,orbit
    // etc.), rather than fighting it.
    m_camera_transitioning = false;
    m_camera_interaction = true;
    cancelCameraAnimation();

    if (quilt_resolution < 0) {
        // If it's not playing on the HOLOPLAY
        // produce continue draging like blender
        //
        float x = _x;
        float y = _y;
        float pd = vera::getDisplayPixelRatio();

        if (x <= 0) x = vera::getWindowWidth() - 2;
        else if (x >= vera::getWindowWidth()) x = 2; 

        if (y <= 0) y = vera::getWindowHeight() - 2;
        else if (y >= vera::getWindowHeight()) y = 2;

        if (x != _x || y != _y) vera::setMousePosition(x, y);
    }

    bool shiftPressed = vera::isShiftPressed();
    bool ctrlPressed = vera::isControlPressed();

    if (uniforms.activeCamera != uniforms.cameras["default"]) {
        // Note: deliberately NOT copying getTarget() here -- see onMousePress.
        uniforms.cameras["default"]->setWorldUp(uniforms.activeCamera->getWorldUp());
        uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
        uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
        uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
        uniforms.cameras["default"]->bFlipped = uniforms.activeCamera->bFlipped;

        // Recalculate orbital parameters from current state to prevent jumps
        uniforms.cameras["default"]->getOrbitAngles(m_camera_azimuth, m_camera_elevation);

        uniforms.activeCamera = uniforms.cameras["default"];
    }

    // Get current camera state from the now-active camera (correct target
    // either way: "default" was just synced above, or this was already the
    // active camera and its target is whatever it should be).
    float currentDistance = glm::length(uniforms.activeCamera->getPosition() - uniforms.activeCamera->getTarget());

    float vel_x = vera::getMouseVelX();
    float vel_y = vera::getMouseVelY();

    // Clamp velocity to prevent jumps
    vel_x = glm::clamp(vel_x, -50.0f, 50.0f);
    vel_y = glm::clamp(vel_y, -50.0f, 50.0f);

    if (uniforms.activeCamera->bFlipped) {
        vel_x = -vel_x;
        vel_y = -vel_y;
    }
    
    if (_button == 1 && !shiftPressed && !ctrlPressed) {
        // Left-button drag is used to pan u_view2d.
        m_view2d = glm::translate(m_view2d, glm::vec2(-vera::getMouseVelX(),-vera::getMouseVelY()) );
        
         // Update orbital angles
        m_camera_azimuth -= vel_x * 0.5f;
        m_camera_elevation -= vel_y * 0.5f;

        // Clamp elevation to prevent gimbal lock
        m_camera_elevation = glm::clamp(m_camera_elevation, -89.0f, 89.0f);

        // Optional user-set interaction constraints (camera,constrain,...);
        // also applied to CAM_ORBIT/CAM_ARC animation in updateCameraAnimation().
        constrainOrbitAngles(m_camera_azimuth, m_camera_elevation);

        uniforms.activeCamera->orbit(m_camera_azimuth, m_camera_elevation, currentDistance);
    } 
    else if (_button == 1 && shiftPressed) {
        uniforms.activeCamera->moveTarget(-vel_x * 0.01f, vel_y * 0.01f);
        
    }
    else if (_button == 1 && ctrlPressed) {
        uniforms.activeCamera->move(-vel_x * 0.01f, 0.0f, vel_y * 0.01f);
    }
    else if (_button == 2) {
        // Right-button or Shift+Ctrl+Left: Zoom (change distance)
        float zoomSpeed = currentDistance * 0.01f; // Zoom speed relative to distance
        currentDistance += vel_y * zoomSpeed;
        
        // Clamp distance to reasonable bounds
        currentDistance = glm::clamp(currentDistance, 0.1f, 1000.0f);

        uniforms.activeCamera->orbit(m_camera_azimuth, m_camera_elevation, currentDistance);
    }
    else if (_button == 3) {
        uniforms.activeCamera->pan(-vel_x * 0.05f);
        uniforms.activeCamera->tilt(-vel_y * 0.05f);
    }
    
}

void GlslViewer::onWindowResize(int _newWidth, int _newHeight) {
    if (uniforms.activeCamera) {
        if (uniforms.activeCamera != uniforms.cameras["default"]) {
                uniforms.cameras["default"]->setTransformMatrix(uniforms.activeCamera->getTransformMatrix());
                uniforms.cameras["default"]->setProjection(uniforms.activeCamera->getProjectionMatrix());
                uniforms.cameras["default"]->setLockedAspect(uniforms.activeCamera->getLockedAspect());
                
                uniforms.activeCamera = uniforms.cameras["default"];
            }
        // GLFW's window-resize callback (which feeds _newWidth/_newHeight
        // here) reports logical/window points, not physical framebuffer
        // pixels -- on a Retina/HiDPI display those differ by
        // getDisplayPixelRatio() (e.g. 2x). Camera::begin() issues
        // glViewport() directly in physical pixels (matching the setup()
        // call at the bottom of GlslViewer::setup(), which already uses
        // getWindowWidth()/getWindowHeight()), so a locked-aspect camera's
        // letterbox rect must be computed in the same physical-pixel units
        // or it ends up half-sized and offset on HiDPI screens.
        uniforms.activeCamera->setViewport(vera::getWindowWidth(), vera::getWindowHeight());
    }

    // Same logical-points-vs-physical-pixels gap as the camera viewport
    // above: _newWidth/_newHeight are window points, but every buffer/FBO
    // below (including m_sceneRender.renderFbo, which postprocessing reads
    // back at native size) needs to be allocated at the real framebuffer
    // resolution, or it silently ends up allocated at half res on a 2x
    // Retina display -- which then clips against a camera viewport rect
    // computed for the full physical size.
    int physWidth = vera::getWindowWidth();
    int physHeight = vera::getWindowHeight();

    for (size_t i = 0; i < uniforms.buffers.size(); i++)
        if (uniforms.buffers[i]->scale > 0.0)
            uniforms.buffers[i]->allocate(  physWidth * uniforms.buffers[i]->scale,
                                            physHeight * uniforms.buffers[i]->scale,
                                            vera::COLOR_FLOAT_TEXTURE);

    for (size_t i = 0; i < uniforms.doubleBuffers.size(); i++) {
        if (uniforms.doubleBuffers[i]->buffer(0).scale > 0.0 || uniforms.doubleBuffers[i]->buffer(1).scale > 0.0) {
            uniforms.doubleBuffers[i]->buffer(0).allocate(  physWidth * uniforms.doubleBuffers[i]->buffer(0).scale,
                                                            physHeight * uniforms.doubleBuffers[i]->buffer(0).scale,
                                                            vera::COLOR_FLOAT_TEXTURE);
            uniforms.doubleBuffers[i]->buffer(1).allocate(  physWidth * uniforms.doubleBuffers[i]->buffer(1).scale,
                                                            physHeight * uniforms.doubleBuffers[i]->buffer(1).scale,
                                                            vera::COLOR_FLOAT_TEXTURE);
        }
    }

    for (size_t i = 0; i < uniforms.pyramids.size(); i++) {
        if (m_pyramid_fbos[i].scale > 0.0) {
            m_pyramid_fbos[i].allocate( physWidth * m_pyramid_fbos[i].scale,
                                        physHeight * m_pyramid_fbos[i].scale,
                                        vera::COLOR_FLOAT_TEXTURE);

            uniforms.pyramids[i].allocate(  physWidth * m_pyramid_fbos[i].scale,
                                            physHeight * m_pyramid_fbos[i].scale);
        }
    }

    for (size_t i = 0; i < uniforms.floods.size(); i++) {
        if (uniforms.floods[i].scale > 0.0) {
            uniforms.floods[i].allocate( physWidth * uniforms.floods[i].scale,
                                         physHeight * uniforms.floods[i].scale,
                                         vera::COLOR_FLOAT_TEXTURE);
        }
    }

    if (quilt_resolution >= 0)
        m_sceneRender.updateBuffers(uniforms, vera::getQuiltWidth(), vera::getQuiltHeight());
    else
        m_sceneRender.updateBuffers(uniforms, physWidth, physHeight);

    if (screenshotFile != "" || isRecording())
        m_record_fbo.allocate(physWidth, physHeight, vera::COLOR_TEXTURE_DEPTH_BUFFER);

    vera::flagChange();
    m_change_viewport = true;
}

void GlslViewer::onScreenshot(std::string _file) {
    #if defined(PYTHON_RENDER)
    if (_file != "") {
    #else
    if (_file != "" && vera::isGL()) {
    #endif
        TRACK_BEGIN("screenshot")

        GLuint fbo = m_record_fbo.getId();

        if (vera::getExt(_file) == "hdr") {
            vera::saveFramebuffer(_file, fbo, vera::getWindowWidth(), vera::getWindowHeight());
        }
        #if defined(SUPPORT_LIBAV) && !defined(PLATFORM_RPI)
        else if (recordingPipe()) {
            int width = vera::getWindowWidth();
            int height = vera::getWindowHeight();
            auto pixels = std::unique_ptr<unsigned char[]>(new unsigned char [width * height * 3]);
            vera::readPixels(fbo, 0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.get());
            recordingPipeFrame( std::move(pixels) );
        }
        #endif
        else {
            int width = vera::getWindowWidth();
            int height = vera::getWindowHeight();
            auto pixels = std::unique_ptr<unsigned char[]>(new unsigned char [width * height * 4]);
            vera::readPixels(fbo, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.get());

            #if defined(SUPPORT_MULTITHREAD_RECORDING) && !defined(PYTHON_RENDER)
            std::shared_ptr<Job> saverPtr = std::make_shared<Job>(std::move(_file), width, height, std::move(pixels), m_task_count, m_max_mem_in_queue);
            /** In the case that we render faster than we can safe frames, more and more frames
             * have to be stored temporary in the save queue. That means that more and more ram is used.
             * If to much is memory is used, we save the current frame directly to prevent that the system
             * is running out of memory. Otherwise we put the frame in to the thread queue, so that we can utilize
             * multilple cpu cores */
            if (m_max_mem_in_queue <= 0) {
                Job& saver = *saverPtr;
                saver();
            }
            else {
                auto func = [saverPtr]() {
                    Job& saver = *saverPtr;
                    saver();
                };
                m_save_threads.Submit(std::move(func));
            }
            #else

            vera::savePixels(_file, pixels.get(), width, height);
            if (vera::getExt(_file) == "png" || 
                vera::getExt(_file) == "jpg" || vera::getExt(_file) == "jpeg")
                m_postprocessing_shader.addDefinesTo(_file);
            
            #endif

        }
    
        if ( !isRecording() )
            std::cout << "Screenshot saved to " << _file << std::endl;

        TRACK_END("screenshot")

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_DST_ALPHA);
    }
}

void GlslViewer::onPassScreenshot(const std::string& _file, vera::Fbo* _fbo) {
    int width = _fbo->getWidth();
    int height = _fbo->getHeight();
    auto pixels = std::unique_ptr<unsigned char[]>(new unsigned char [width * height * 4]);
    vera::readPixels(_fbo->getId(), 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.get());
    if (vera::savePixels(_file, pixels.get(), width, height))
        std::cout << "Screenshot saved to " << _file << std::endl;
}

void GlslViewer::onPlot() {
    // if ( !vera::isGL() )
    //     return;
    if (!m_sceneRender.renderFbo.isAllocated())
        return;

    if ( (m_plot == PLOT_LUMA || m_plot == PLOT_RGB || m_plot == PLOT_RED || m_plot == PLOT_GREEN || m_plot == PLOT_BLUE ) && haveChange() ) {
        TRACK_BEGIN("plot::histogram")


        // Extract pixels
        int w = vera::getWindowWidth();
        int h = vera::getWindowHeight();
        int c = 4;  // RGBA format (required for WebGL compatibility)
        int total = w * h * c;
        unsigned char* pixels = new unsigned char[total];
        vera::readPixels(m_sceneRender.renderFbo.getId(), 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

        // Count frequencies of appearances (weighted by alpha, ignoring transparent pixels)
        float max_rgb_freq = 0;
        float max_luma_freq = 0;
        glm::vec4 freqs[256];
        for (int i = 0; i < total; i += c) {
            // Skip fully transparent pixels
            unsigned char alpha = pixels[i+3];
            if (alpha == 0)
                continue;
            
            // Weight contributions by alpha to properly average visible geometry
            float alpha_weight = alpha / 255.0f;
            
            m_plot_values[pixels[i]].r += alpha_weight;
            if (m_plot_values[pixels[i]].r > max_rgb_freq)
                max_rgb_freq = m_plot_values[pixels[i]].r;

            m_plot_values[pixels[i+1]].g += alpha_weight;
            if (m_plot_values[pixels[i+1]].g > max_rgb_freq)
                max_rgb_freq = m_plot_values[pixels[i+1]].g;

            m_plot_values[pixels[i+2]].b += alpha_weight;
            if (m_plot_values[pixels[i+2]].b > max_rgb_freq)
                max_rgb_freq = m_plot_values[pixels[i+2]].b;

            int luma = 0.299 * pixels[i] + 0.587 * pixels[i+1] + 0.114 * pixels[i+2];
            m_plot_values[luma].a += alpha_weight;
            if (m_plot_values[luma].a > max_luma_freq)
                max_luma_freq = m_plot_values[luma].a;
        }
        delete[] pixels;

        // Normalize frequencies
        for (int i = 0; i < 256; i ++)
            m_plot_values[i] = m_plot_values[i] / glm::vec4(max_rgb_freq, max_rgb_freq, max_rgb_freq, max_luma_freq);

        if (m_plot_texture == nullptr)
            m_plot_texture = new vera::Texture();
        m_plot_texture->load(256, 1, 4, 32, &m_plot_values[0], vera::NEAREST, vera::CLAMP);

        uniforms.textures["u_plotData"] = m_plot_texture;
        uniforms.flagChange();
        TRACK_END("plot::histogram")
    }

    else if (m_plot == PLOT_FPS ) {
        TRACK_BEGIN("plot::fps")

        // Push back values one position
        for (int i = 0; i < 255; i ++)
            m_plot_values[i] = m_plot_values[i+1];
        m_plot_values[255] = glm::vec4( vera::getFps()/60.0f, 0.0f, 0.0f, 1.0f);

        if (m_plot_texture == nullptr)
            m_plot_texture = new vera::Texture();

        m_plot_texture->load(256, 1, 4, 32, &m_plot_values[0], vera::NEAREST, vera::CLAMP);
        // uniforms.textures["u_sceneFps"] = m_plot_texture;

        TRACK_END("plot::fps")
    }

    else if (m_plot == PLOT_MS ) {
        TRACK_BEGIN("plot::ms")

        // Push back values one position
        for (int i = 0; i < 255; i ++)
            m_plot_values[i] = m_plot_values[i+1];
        m_plot_values[255] = glm::vec4( vera::getDelta(), 0.0f, 0.0f, 1.0f);

        if (m_plot_texture == nullptr)
            m_plot_texture = new vera::Texture();

        m_plot_texture->load(256, 1, 4, 32, &m_plot_values[0], vera::NEAREST, vera::CLAMP);

        // uniforms.textures["u_sceneMs"] = m_plot_texture;

        TRACK_END("plot::ms")
    }
}
