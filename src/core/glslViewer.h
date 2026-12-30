#pragma once

#include "json.hpp"
#include "vera/ops/fs.h"

#include <atomic>

#if defined(SUPPORT_MULTITHREAD_RECORDING)
#include "thread_pool/thread_pool.hpp"
#endif

#include <mutex>
#include <thread>
#include <vector>

#include "sceneRender.h"
#include "tools/files.h"
#include "vera/ops/string.h"

enum ShaderType {
    FRAGMENT = 0,
    VERTEX = 1
};

enum PlotType {
    PLOT_OFF = 0,
    PLOT_LUMA, PLOT_RED, PLOT_GREEN, PLOT_BLUE, PLOT_RGB,
    PLOT_FPS, PLOT_MS
};

const std::string plot_options[] = { "off", "luma", "red", "green", "blue", "rgb", "fps", "ms" };

typedef std::vector<vera::Fbo>       FboList;
typedef std::vector<vera::Shader>    ShaderList;

class GlslViewer {
public:
    GlslViewer();
    virtual ~GlslViewer();
    
    // Main stages
    void                loadAssets(WatchFileList &_files);
    void                loadModel(vera::Model* _model);

    // Add (or re-point) a named geometry file and load it on the render thread.
    // Backs `model,<name>,load,<path>`; returns false if the file doesn't exist.
    bool                addGeometry(WatchFileList& _files, const std::string& _path, const std::string& _name);
    static std::string  geometryName(const WatchFile& _file);
    void                waitForGeometry(float _timeoutSec = 60.0f);  // block (off the render thread) until queued loads are done
    void                commandsInit(CommandList &_commands);

    // Switches to a loaded named camera (e.g. one loaded from a COLMAP
    // camera.csv) by id, syncing "default" for orbiting. Returns false if
    // no camera with that id is loaded. Shared by the "camera" console
    // command and the auto-select-first-camera-on-load behavior. Animates
    // the transition (position/orientation/projection) over
    // m_camera_transition_duration seconds unless _animate is false (used
    // for the very first, load-time selection, which should be instant).
    bool                selectCamera(const std::string& _id, bool _animate = true);

    void                setFrame(size_t _frame);
    // _pwd: folder relative #includes resolve from (the folder of the file the source replaces)
    void                setSource(ShaderType _type, const std::string& _source, const std::string& _pwd = "");
    void                resetShaders(WatchFileList &_files);

    bool                haveChange();

    void                renderPrep();
    void                render();
    void                renderPost();
    void                renderUI();
    void                renderDone();

    bool                isReady();

    void                addDefine( const std::string &_define, const std::string &_value = "");
    void                delDefine( const std::string &_define );

    // Getting some data out of Sandbox
    const std::string&  getSource( ShaderType _type ) const;
    // Origin (file, line) of every line of getSource(), to map shader errors back to files
    const vera::GlslSourceMap& getSourceMap( ShaderType _type ) const;

    // Shader compilation state/diagnostics as JSON (errors mapped back to file:line).
    // _all = false only lists shaders with errors or warnings.
    nlohmann::json      shaderErrors(bool _all = false) const;
    static std::string  shaderErrorsToString(const nlohmann::json& _errors);
    SceneRender&        getSceneRender() { return m_sceneRender; }

    void                printDependencies( ShaderType _type ) const;
    
    // Some events
    void                onScroll( float _yoffset );
    void                fastForwardCamera(float _sec); // play camera animations forward (clip starting at second N)
    void                onMousePress( float _x, float _y, int _button );
    void                onMouseMove( float _x, float _y );
    void                onMouseDrag( float _x, float _y, int _button );
    void                onWindowResize( int _newWidth, int _newHeight );
    void                onFileChange( WatchFileList &_files, int _index );
    void                onScreenshot( std::string _file );
    void                onPassScreenshot( const std::string& _file, vera::Fbo* _fbo );
    void                onPlot();
   
    // Include folders
    vera::StringList    include_folders;

    // Uniforms
    Uniforms            uniforms;

    // Screenshot file for the frame being rendered. Only the render thread may
    // write it; other threads (console, MCP) call requestScreenshot() instead.
    std::string         screenshotFile;
    std::string         screenshotTarget;       // render pass to save instead of the final frame ("" = final frame)
    void                requestScreenshot(const std::string& _file, const std::string& _target = "");

    // Render pass by uniform name (ex: u_buffer0, u_doubleBuffer1, u_scene, u_sceneNormal, u_scenePosition,
    // u_sceneBuffer0) or nullptr. Names without the "u_" prefix are accepted too.
    vera::Fbo*          getPassFbo(const std::string& _name);
    std::vector<std::string> getPassNames();

    // Orbit distance framing the scene like _legacyDist did at the old ~58.31 deg default FOV.
    float               fitDistance(const vera::Camera* _cam, float _legacyDist) const;
    bool                screenshotPending();

    // Quilt/Lenticular
    std::string         lenticular;
    int                 quilt_resolution;
    int                 quilt_tile;

    // States
    int                 frag_index;
    int                 vert_index;
    int                 geom_index;             // index (into the WatchFileList) of the first geometry file, or -1. Kept for the Python API and single-geometry commands.
    std::vector<int>    geom_indices;           // indices of ALL loaded geometry files (may combine meshes, point clouds and splats)
    bool                hasGeometry() const { return !geom_indices.empty(); }
    bool                verbose;
    bool                cursor;
    bool                help;
    bool                fxaa;

protected:
    // Screenshot asked for by another thread, latched into screenshotFile at the
    // start of the next frame (see renderPrep()).
    std::mutex          m_screenshotMutex;
    std::string         m_screenshotRequest;
    std::string         m_screenshotTargetRequest;

    void                _updateBuffers();
    void                _renderBuffers();

    // Geometry files whose reload was requested from the file-watcher thread.
    // GL resources (VBOs, shaders, textures) can only be touched on the render
    // thread, so onFileChange() just enqueues here and renderPrep() drains it.
    // Each entry is {path, model name/prefix}: the same path can be queued
    // more than once under different names (instances).
    struct GeomReload { std::string path; std::string name; };
    std::vector<GeomReload>  m_geom_reload_queue;
    std::mutex               m_geom_reload_mutex;

    // Load one geometry file under _name, first deleting exactly the models
    // that name produced last time (not a prefix match: reloading "skull" must
    // not delete an instance called "skull_b"). Returns the new model keys.
    std::vector<std::string> loadGeometryFile(const std::string& _path, const std::string& _name);
    std::map<std::string, std::vector<std::string> > m_geom_models;   // name -> model keys it loaded
    void                     processGeometryReloads();
    std::atomic<int>         m_geom_pending{0};                 // queued, not yet loaded
    std::atomic<std::thread::id> m_render_thread{};
    std::atomic<unsigned long>   m_frames_done{0};              // frames completed (end of renderPost)

    // Every define set through addDefine() (-D, `define,...`, internal ones),
    // replayed onto models created after it was set (hot-reload, instances).
    vera::DefinesMap         m_global_defines;

    // Same deal for IMAGE/CUBEMAP files: reloading a texture calls Texture::load(),
    // which makes GL calls (glGenTextures/glTexImage2D). The file-watcher thread
    // has no current GL context, so onFileChange() enqueues here and renderPrep()
    // performs the reload on the render thread.
    struct TexReload { FileType type; std::string filename; bool vFlip; };
    std::vector<TexReload>   m_tex_reload_queue;
    std::mutex               m_tex_reload_mutex;

    // Main Shader
    std::string         m_frag_source;
    std::string         m_vert_source;

    vera::GlslSourceMap m_frag_map;
    vera::GlslSourceMap m_vert_map;

    // Dependencies
    vera::StringList    m_vert_dependencies;
    vera::StringList    m_frag_dependencies;

    // Buffers
    ShaderList          m_buffers_shaders;
    int                 m_buffers_total;

    // Double Buffers
    ShaderList          m_doubleBuffers_shaders;
    int                 m_doubleBuffers_total;

    // Pyramids
    FboList             m_pyramid_fbos;
    ShaderList          m_pyramid_subshaders;
    vera::Shader        m_pyramid_shader;
    int                 m_pyramid_total;

    // Floods
    ShaderList          m_flood_subshaders;
    vera::Shader        m_flood_shader;
    int                 m_flood_total;

    // A. CANVAS
    vera::Shader        m_canvas_shader;

    // B. SCENE
    SceneRender         m_sceneRender;
    
    // Postprocessing
    vera::Shader        m_postprocessing_shader;
    bool                m_postprocessing;
    
    // Cursor
    std::unique_ptr<vera::Vbo>      m_cross_vbo;

    // debug plot texture and shader for histogram or fps plots
    vera::Shader                    m_plot_shader;
    vera::Texture*                  m_plot_texture;
    glm::vec4                       m_plot_values[256];
    PlotType                        m_plot;

    // Recording
    vera::Fbo                       m_record_fbo;
    #if defined(SUPPORT_MULTITHREAD_RECORDING)
    std::atomic<int>                m_task_count {0};
    std::atomic<long long>          m_max_mem_in_queue {0};
    thread_pool::ThreadPool         m_save_threads;
    #endif

    // Other state properties
    glm::mat3                       m_view2d;
    float                           m_time_offset;
    float                           m_fixed_time;
    
    glm::vec3                       m_camera_target;
    float                           m_camera_azimuth;
    float                           m_camera_elevation;
    std::string                     m_camera_id;

    // Optional per-axis limits on orbiting -- both mouse/touch interaction
    // and CAM_ORBIT/CAM_ARC animation (set via "camera,constrain,az|el,<min>,
    // <max>"). min/max are offsets in degrees from m_camera_az/el_origin --
    // the azimuth/elevation the camera actually had when it was selected
    // (see finishCameraSelection()), NOT world-frame zero, since a COLMAP
    // camera's "facing the model" angle is arbitrary in that frame.
    bool                            m_camera_az_constrained;
    float                           m_camera_az_min;
    float                           m_camera_az_max;
    bool                            m_camera_el_constrained;
    float                           m_camera_el_min;
    float                           m_camera_el_max;
    float                           m_camera_az_origin;
    float                           m_camera_el_origin;
    void                            constrainOrbitAngles(float& _az, float& _el);

    // Animated transition between named cameras (see selectCamera()),
    // advanced once per frame in updateCameraTransition().
    void                            updateCameraTransition();
    void                            finishCameraSelection(const std::string& _id);
    void                            applyCameraMatrixUniforms(vera::Camera* _cam);
    bool                            m_camera_transitioning;
    float                           m_camera_transition_time;
    float                           m_camera_transition_duration;
    std::string                     m_camera_transition_target_id;
    glm::vec3                       m_camera_transition_from_pos;
    glm::quat                       m_camera_transition_from_rot;
    glm::mat4                       m_camera_transition_from_proj;

    // Camera animation (camera,orbit / arc / dolly / truck / pedestal / pan /
    // tilt / roll). Any combination can run at once ("stacked") -- e.g.
    // camera,arc,45 then camera,dolly,1,2 arcs and dollies simultaneously.
    // Each mode tracks its own on/off + phase + params in m_cam_anims[]; they
    // all play every frame in updateCameraAnimation(), combined into one pose,
    // until a mouse gesture (see onMousePress/onMouseDrag/onScroll) clears
    // every mode's `active` flag. m_cam_anim_speed is a global rate multiplier
    // shared with the named-camera transition above.
    enum CameraAnim { CAM_NONE, CAM_ORBIT, CAM_ARC, CAM_DOLLY,
                      CAM_TRUCK, CAM_PEDESTAL, CAM_PAN, CAM_TILT, CAM_ROLL,
                      CAM_ANIM_COUNT };
    struct CameraAnimState {
        bool  active = false;
        float phase = 0.0f;  // advances by getDelta()*speed while active
        float amp = 0.0f;    // ping-pong amplitude (deg or world units)
        float min = 0.0f;    // dolly min distance (amp/min are equal for non-dolly modes)
        float max = 0.0f;    // dolly max distance
    };
    void                            startCameraAnimation(CameraAnim _mode, float _a = 0.0f, float _b = 0.0f);
    void                            updateCameraAnimation();
    void                            cancelCameraAnimation(); // called on mouse gestures; remembers the animation(s) for camera,resume
    CameraAnimState                 m_cam_anims[CAM_ANIM_COUNT]; // index 0 (CAM_NONE) unused
    float                           m_cam_anim_speed;        // global animation speed multiplier
    // camera,resume,<sec> -- if a mouse gesture interrupts running
    // animation(s), auto-restart them (with the same params, from wherever
    // the user left the camera) after this many idle seconds. <= 0 disables
    // it. m_cam_anim_paused[mode] marks which modes were interrupted;
    // m_cam_idle_elapsed counts up while idle and resets on every mouse
    // gesture.
    float                           m_cam_idle_timeout;
    float                           m_cam_idle_elapsed;
    bool                            m_cam_anim_paused[CAM_ANIM_COUNT] = {};
    // Base pose captured when the first animation of a session starts
    // (offsets are applied relative to this every frame, so the oscillation
    // never drifts and stops cleanly; later modes stacked on top of an
    // already-running one reuse this same base instead of re-capturing it,
    // so they don't cause the running one(s) to jump).
    glm::vec3                       m_cam_base_pos;
    glm::vec3                       m_cam_base_target;
    glm::quat                       m_cam_base_rot;
    float                           m_cam_base_az;
    float                           m_cam_base_el;
    float                           m_cam_base_dist;

    // camera,resume,animation,<bool> -- when true, camera,resume's idle-timeout
    // restart (above) eases the camera back to the pose it had right before the
    // mouse gesture that interrupted the animation, then continues the
    // animation's phase from where it was paused instead of restarting it from
    // the current (dragged-to) pose at phase 0.
    bool                            m_cam_resume_restore;
    // Pose captured in cancelCameraAnimation() at the moment a mouse gesture
    // interrupts a running animation (only when m_cam_resume_restore is on) --
    // i.e. the camera's pose right before that interaction began.
    glm::vec3                       m_cam_pre_pos;
    glm::vec3                       m_cam_pre_target;
    glm::quat                       m_cam_pre_rot;
    // Ease-back transition (see beginCameraResume/updateCameraResume), driven
    // like updateCameraTransition() by m_cam_anim_speed over
    // m_camera_transition_duration seconds.
    void                            beginCameraResume();
    void                            updateCameraResume();
    bool                            m_cam_resuming;
    float                           m_cam_resume_time;
    glm::vec3                       m_cam_resume_from_pos;
    glm::quat                       m_cam_resume_from_rot;

    vera::ShaderErrorResolve        m_error_screen;
    bool                            m_change_viewport;
    bool                            m_camera_interaction;   // user dragged/panned/zoomed the camera this frame (u_cameraDrag)
    bool                            m_update_buffers;

    bool                            m_initialized;

    //  Debug
    bool                            m_showTextures;
    bool                            m_showPasses;
};
