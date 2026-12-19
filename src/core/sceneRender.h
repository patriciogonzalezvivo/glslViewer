#pragma once

#include <map>
#include <mutex>
#include <memory>
#include <vector>
#include "uniforms.h"
#include "tools/command.h"

#include "vera/gl/gl.h"
#include "vera/gl/vbo.h"
#include "vera/gl/shader.h"
#include "vera/gl/textureCube.h"
#include "vera/types/model.h"
#include "vera/gl/defines.h"
#include "vera/gl/texture.h"

// Per-model state set through the `model,<name>,...` commands. Kept apart from
// the vera::Model objects (keyed by the command's target name) so it survives
// every way a model gets recreated: geometry hot-reload, `models,clear` +
// loadAssets (the WASM loadAsset path), or a model that is only loaded later
// (`model,<name>,load,<path>`). loadScene() re-applies it to whatever models
// exist.
//
// A key targets a model by exact name OR, as a group, every model a geometry
// file loaded under that name -- the sub-models one OBJ/GLB/PLY produces
// (e.g. "skull" -> "skull_bottom", "skull_top"; see setModelGroup()). Groups
// come from file ownership, not name prefixes, so "skull" never catches an
// instance called "skull_b". When a group key and an exact key both match a
// model they compose like a scene graph: group (file) first, then the model.
struct ModelProps {
    glm::mat4   base        = glm::mat4(1.0f);   // "matrix": applied first (frame fix / recentre)
    glm::vec3   position    = glm::vec3(0.0f);   // then scale, rotation, translation
    glm::quat   rotation    = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3   scale       = glm::vec3(1.0f);
    vera::DefinesMap defines;
    std::map<std::string, std::string>          textures;   // sampler uniform -> image path
    std::map<std::string, std::vector<float> >  uniforms;   // uniform -> 1-4 (float/vecN), 9 (mat3) or 16 (mat4) values
    int         visible     = -1;   // -1 unset, 0 hidden, 1 shown
    int         transparent = -1;   // -1 unset, 0 opaque, 1 transparent

    glm::mat4   local() const;
};
typedef std::map<std::string, ModelProps> ModelPropsMap;

class SceneRender {
public:

    SceneRender();
    virtual ~SceneRender();

    void            commandsInit(CommandList& _commands, Uniforms& _uniforms);
    void            uniformsInit(Uniforms& _uniforms);

    bool            loadScene(Uniforms& _uniforms);
    bool            clearScene();
    void            setShaders(Uniforms& _uniforms, const std::string& _fragmentShader, const std::string& _vertexShader);

    void            addDefine(const std::string& _define, const std::string& _value);
    void            delDefine(const std::string& _define);
    void            printDefines();

    void            setBlend(vera::BlendMode _blend) { m_blend = _blend; }
    vera::BlendMode getBlend() const { return m_blend; }

    void            setCulling(vera::CullingMode _culling) { m_culling = _culling; }
    vera::CullingMode getCulling() { return m_culling; }

    // Per-model props (see ModelProps). applyModelProps() pushes the stored
    // state onto every loaded model; updateBounds() recomputes the scene
    // center/area from the *transformed* model bounding boxes.
    void            applyModelProps(Uniforms& _uniforms);
    void            updateBounds(Uniforms& _uniforms);
    bool            isModelVisible(const vera::Model* _model) const;
    bool            isModelTransparent(const vera::Model* _model) const;
    void            resetModelProps(Uniforms& _uniforms);   // forget all props, models back to identity
    void            setModelGroup(const std::string& _name, const std::vector<std::string>& _models);
    void            clearModelGroups();

    // Bind a model's own textures/uniforms (`model,<name>,texture|uniform,...`)
    // onto _shader, overriding the scene-wide ones of the same name. Call
    // after Uniforms::feedTo(), on the render thread (loads textures lazily).
    void            feedModelProps(vera::Model* _model, vera::Shader* _shader);
    bool            textureFlip = true;     // same vertical flip as the scene's textures (-vFlip)

    glm::vec3       getCenter() const { return m_center; }
    float           getArea() const { return m_area; }
    
    size_t          getBuffersTotal() const { return m_buffers_total; }
    void            updateBuffers(Uniforms& _uniforms, int _width, int _height);
    void            printBuffers();

    void            render(Uniforms& _uniforms);
    void            renderFloor(Uniforms& _uniforms);
    void            renderDevLook(Uniforms& _uniforms);
    void            renderBackground(Uniforms& _uniforms);
    void            renderDebug(Uniforms& _uniforms);
    void            renderShadowMap(Uniforms& _uniforms);
    void            renderNormalBuffer(Uniforms& _uniforms);
    void            renderPositionBuffer(Uniforms& _uniforms);
    void            renderBuffers(Uniforms& _uniforms);

    bool            showGrid;
    bool            showAxis;
    bool            showBBoxes;
    bool            showCubebox;

    vera::Fbo       renderFbo;
    vera::Fbo       normalFbo;
    vera::Fbo       positionFbo;
    BuffersList     buffersFbo;

    bool            dynamicShadows;

protected:
    std::vector<std::string>    matchingPropKeys(const std::string& _modelName) const;
    bool                        modelCommand(Uniforms& _uniforms, const std::string& _line);

    bool                        keyMatches(const std::string& _key, const std::string& _modelName) const;
    void                        collectModelTextures();

    // m_model_props / m_model_groups are written by `model,...` commands, which
    // natively run on the console thread while the render thread reads them.
    mutable std::recursive_mutex m_props_mutex;
    ModelPropsMap               m_model_props;
    std::map<std::string, vera::Texture*> m_model_textures;  // path -> texture (nullptr = failed to load)
    bool                        m_model_textures_dirty = false;
    std::map<std::string, std::vector<std::string> > m_model_groups;   // file name -> model keys it loaded
    vera::Node                  m_origin;
    glm::vec3                   m_center;
    float                       m_area;

    // Camera
    vera::BlendMode             m_blend;
    vera::CullingMode           m_culling;
    bool                        m_depth_test;
    
    // Light
    std::unique_ptr<vera::Vbo>  m_lightUI_vbo;
    vera::Shader                m_lightUI_shader;
    vera::BoundingBox           m_casters;      // visible models (before m_origin), what the shadow maps cover
    bool                        m_shadows;

    // Background
    vera::Shader                m_background_shader;
    bool                        m_background;

    // CubeMap
    vera::Shader                m_cubemap_shader;
    std::unique_ptr<vera::Vbo>  m_cubemap_vbo;

    // Floor
    vera::Model                 m_floor;
    float                       m_floor_height;
    int                         m_floor_subd_target;
    int                         m_floor_subd;

    // DevLook
    std::vector<vera::Model*>   m_devlook_spheres;
    std::vector<vera::Model*>   m_devlook_billboards;

    // UI Grid
    std::unique_ptr<vera::Vbo>  m_grid_vbo;
    std::unique_ptr<vera::Vbo>  m_axis_vbo;

    glm::vec3                   m_ssaoSamples[64];
    glm::vec3                   m_ssaoNoise[16];

    size_t                      m_buffers_total;

    // True when the user's own fragment shader provides a SCENE_BUFFER_NORMAL /
    // SCENE_BUFFER_POSITION branch, so those G-buffers render with their frag+
    // vert shaders (see setShaders). For gaussian splats this also swaps out the
    // built-in renderNormal()/renderPosition() for the user's shader.
    bool                        m_normal_buffer_custom;
    bool                        m_position_buffer_custom;

    bool                        m_commands_loaded;
    bool                        m_uniforms_loaded;
};
