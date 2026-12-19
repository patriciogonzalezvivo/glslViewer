
#include "sceneRender.h"

#ifndef PLATFORM_WINDOWS
#include <unistd.h>
#endif

#include <sys/stat.h>
#include <random>
#include <algorithm>
#include <cstdlib>
#include <set>

#include "glm/gtc/type_ptr.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "glm/gtx/quaternion.hpp"

#include "vera/ops/fs.h"
#include "vera/ops/draw.h"
#include "vera/ops/math.h"
#include "vera/window.h"
#include "vera/ops/string.h"
#include "vera/ops/geom.h"
#include "vera/ops/meshes.h"
#include "vera/shaders/defaultShaders.h"
#include "vera/xr/xr.h"

#include "tools/text.h"


#if defined(DEBUG)

#define TRACK_BEGIN(A) if (_uniforms.tracker.isRunning()) _uniforms.tracker.begin(A); 
#define TRACK_END(A) if (_uniforms.tracker.isRunning()) _uniforms.tracker.end(A); 

#else 

#define TRACK_BEGIN(A) 
#define TRACK_END(A)

#endif

SceneRender::SceneRender(): 
    // Debug State
    showGrid(false), showAxis(false), showBBoxes(false), showCubebox(false),
    // Camera.
    m_blend(vera::BLEND_ALPHA), m_culling(vera::CULL_NONE), m_depth_test(true),
    // Light
    dynamicShadows(false), m_shadows(false),
    // Background
    m_background(false), 
    // Floor
    m_floor_height(0.0), m_floor_subd_target(-1), m_floor_subd(-1),

    m_buffers_total(0),
    m_normal_buffer_custom(false), m_position_buffer_custom(false),
    m_commands_loaded(false), m_uniforms_loaded(false)
    {
    m_origin.setPosition(glm::vec3(0.0));
}

SceneRender::~SceneRender() {
}

void SceneRender::commandsInit(CommandList& _commands, Uniforms& _uniforms) {
    if (!m_commands_loaded) {

        // ADD COMMANDS
        // ----------------------------------------- 
        _commands.push_back(Command("model", [&](const std::string& _line){ 
            return modelCommand(_uniforms, _line);
        },
        "model[,<name>[,position|rotation|scale|matrix|transform|define|undefine|texture|untexture|uniform|ununiform|visible|transparent|reset|load[,<values>]]]",
        "get/set a model's (or a whole file's) transform -- position,x,y,z | rotation,rx,ry,rz (deg) or qx,qy,qz,qw | scale,s or sx,sy,sz | matrix,<16 col-major> (base, applied first) | transform (final, read only) --, its own define,KEY[,VALUE] / undefine,KEY, texture,<u_name>,<path> / untexture,<u_name>, uniform,<u_name>,<values> / ununiform,<u_name>, visible|transparent,on|off|toggle, reset"));

        _commands.push_back(Command("origin", [&](const std::string& _line){ 
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 4) {
                m_origin.setPosition( glm::vec3(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3])) );
                return true;
            }
            else {
                glm::vec3 pos = m_origin.getPosition();
                std::cout << pos.x << ',' << pos.y << ',' << pos.z << std::endl;
                return true;
            }
            return false;
        },
        "origin[,<x>,<y>,<z>]", "get or set the origin position."));

        _commands.push_back(Command("material", [&](const std::string& _line){ 
            if (_line == "materials") {
                for (vera::MaterialsMap::iterator it = _uniforms.materials.begin(); it != _uniforms.materials.end(); it++)
                    std::cout << it->second->name << std::endl;
                return true;
            }
            else {
                std::vector<std::string> values = vera::split(_line,',');
                if (values.size() == 2 && values[0] == "material") {
                    for (vera::MaterialsMap::iterator it = _uniforms.materials.begin(); it != _uniforms.materials.end(); it++) {
                        if (it->second->name == values[1]) {
                            it->second->printDefines();
                            return true;
                        }
                    }
                }
            }

            return false;
        },
        "materials", "print all the materials names"));

        _commands.push_back(Command("blend", [&](const std::string& _line){ 
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 1) {
                if (getBlend() == vera::BLEND_NONE) std::cout << "none" << std::endl;
                else if (getBlend() == vera::BLEND_ALPHA) std::cout << "alpha" << std::endl;
                else if (getBlend() == vera::BLEND_ADD) std::cout << "add" << std::endl;
                else if (getBlend() == vera::BLEND_MULTIPLY) std::cout << "multiply" << std::endl;
                else if (getBlend() == vera::BLEND_SCREEN) std::cout << "screen" << std::endl;
                else if (getBlend() == vera::BLEND_SUBSTRACT) std::cout << "substract" << std::endl;
                
                return true;
            }
            else if (values.size() == 2) {
                if (values[1] == "none" || values[1] == "off") setBlend(vera::BLEND_NONE);
                else if (values[1] == "alpha") setBlend(vera::BLEND_ALPHA);
                else if (values[1] == "add") setBlend(vera::BLEND_ADD);
                else if (values[1] == "multiply") setBlend(vera::BLEND_MULTIPLY);
                else if (values[1] == "screen") setBlend(vera::BLEND_SCREEN);
                else if (values[1] == "substract") setBlend(vera::BLEND_SUBSTRACT);

                return true;
            }

            return false;
        },
        "blend[,alpha|add|multiply|screen|substract]", "get or set the blending modes"));

        _commands.push_back(Command("depth_test", [&](const std::string& _line){ 
            if (_line == "depth_test") {
                std::string rta = m_depth_test ? "on" : "off";
                std::cout <<  rta << std::endl; 
                return true;
            }
            else {
                std::vector<std::string> values = vera::split(_line,',');
                if (values.size() == 2 && vera::parseBool(values[1], m_depth_test)) {
                    return true;
                }
            }
            return false;
        },
        "depth_test[,on|off]", "turn on/off depth test"));

        _commands.push_back(Command("culling", [&](const std::string& _line){ 
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 1) {
                if (getCulling() == vera::CULL_NONE) std::cout << "none" << std::endl;
                else if (getCulling() == vera::CULL_FRONT) std::cout << "front" << std::endl;
                else if (getCulling() == vera::CULL_BACK) std::cout << "back" << std::endl;
                else if (getCulling() == vera::CULL_BOTH) std::cout << "both" << std::endl;

                return true;
            }
            else if (values.size() == 2) {
                if (values[1] == "none") setCulling(vera::CULL_NONE);
                else if (values[1] == "front") setCulling(vera::CULL_FRONT);
                else if (values[1] == "back") setCulling(vera::CULL_BACK);
                else if (values[1] == "both") setCulling(vera::CULL_BOTH);

                return true;
            }

            return false;
        },
        "culling[,none|front|back|both]", "get or set the culling modes"));
        
        _commands.push_back(Command("dynamic_shadows", [&](const std::string& _line){ 
            if (_line == "dynamic_shadows") {
                std::string rta = dynamicShadows ? "on" : "off";
                std::cout <<  rta << std::endl; 
                return true;
            }
            else {
                std::vector<std::string> values = vera::split(_line,',');
                if (values.size() == 2 && vera::parseBool(values[1], dynamicShadows)) {
                    return true;
                }
            }
            return false;
        },
        "dynamic_shadows[,on|off]", "get or set dynamic shadows"));

        _commands.push_back(Command("floor_color", [&](const std::string& _line){ 
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 4) {
                std::string str_color = "vec4("+values[1]+","+values[2]+","+values[3]+",1.0)"; 
                addDefine("FLOOR_COLOR",str_color);
                
                _uniforms.setGroundAlbedo( glm::vec3(vera::toFloat(values[1]), vera::toFloat(values[2]), vera::toFloat(values[3])) );
                _uniforms.activeCubemap = _uniforms.cubemaps["default"];
                return true;
            }
            else {
                glm::vec3 ground = _uniforms.getGroundAlbedo();
                std::cout << ground.x << ',' << ground.y << ',' << ground.z << std::endl;
                return true;
            }
            return false;
        },
        "floor_color[,<r>,<g>,<b>]", "get or set the ground color of the skybox."));
        
        _commands.push_back(Command("floor", [&](const std::string& _line) {
            std::vector<std::string> values = vera::split(_line,',');

            if (_line == "floor") {
                // std::string rta = m_floor_subd > 0 ? vera::toString(m_floor_subd) : "off";

                std::string rta = m_floor_subd_target > -1 ? "on" : "off";
                std::cout << rta << std::endl; 
                return true;
            }
            else {
                if (values.size() == 2) {
                    if (values[1] == "res")
                        std::cout << m_floor_subd_target << std::endl;
                    else if (values[1] == "toggle")
                        values[1] = m_floor_subd_target >= 0 ? "off" : "on";
                    else if (values[1] == "off")
                        m_floor_subd_target = -1;
                    else if (values[1] == "on") {
                        if (m_floor_subd_target == -1)
                            m_floor_subd_target = 0;
                    }
                    else
                        m_floor_subd_target = vera::toInt(values[1]);

                    return true;
                }
            }
            return false;
        },
        "floor[,on|off|toggle|res|<subD_level>]", "show/hide floor or presice the subdivision level"));

        _commands.push_back(Command("grid", [&](const std::string& _line){
            if (_line == "grid") {
                std::string rta = showGrid ? "on" : "off";
                std::cout << rta << std::endl; 
                return true;
            }
            else {
                std::vector<std::string> values = vera::split(_line,',');
                if (values.size() == 2) {
                    bool on = !showGrid;
                    if (values[1] != "toggle" && !vera::parseBool(values[1], on))
                        return false;
                    showGrid = on;
                    return true;
                }
            }
            return false;
        },
        "grid[,on|off]", "show/hide grid"));

        _commands.push_back(Command("axis", [&](const std::string& _line){
            if (_line == "axis") {
                std::string rta = showAxis ? "on" : "off";
                std::cout << rta << std::endl; 
                return true;
            }
            else {
                std::vector<std::string> values = vera::split(_line,',');
                if (values.size() == 2) {
                    bool on = !showAxis;
                    if (values[1] != "toggle" && !vera::parseBool(values[1], on))
                        return false;
                    showAxis = on;
                    return true;
                }
            }
            return false;
        },
        "axis[,on|off]", "show/hide axis"));

        _commands.push_back(Command("bboxes", [&](const std::string& _line){
            if (_line == "bboxes") {
                std::string rta = showBBoxes ? "on" : "off";
                std::cout << rta << std::endl; 
                return true;
            }
            else {
                std::vector<std::string> values = vera::split(_line,',');
                if (values.size() == 2) {
                    bool on = !showBBoxes;
                    if (values[1] != "toggle" && !vera::parseBool(values[1], on))
                        return false;
                    showBBoxes = on;
                    return true;
                }
            }
            return false;
        },
        "bboxes[,on|off]", "show/hide models bounding boxes"));
        m_commands_loaded = true;
    }
}

// ------------------------------------------------------------------------- MODEL PROPS
//
// See ModelProps in sceneRender.h. The `model,<name>,...` command family only
// edits m_model_props; applyModelProps() is what pushes that state onto the
// vera::Model objects (and is re-run by loadScene() after every (re)load).

glm::mat4 ModelProps::local() const {
    return  glm::translate(glm::mat4(1.0f), position) *
            glm::toMat4(rotation) *
            glm::scale(glm::mat4(1.0f), scale) *
            base;
}

namespace {

bool parseNumber(const std::string& _str, float& _out) {
    size_t b = _str.find_first_not_of(" \t");
    size_t e = _str.find_last_not_of(" \t");
    double v;
    if (b == std::string::npos || !vera::parseNumber(_str.substr(b, e - b + 1), v))
        return false;
    _out = (float)v;
    return true;
}

// Parse values[_from .. _from+_n) as floats.
bool parseNumbers(const std::vector<std::string>& _values, size_t _from, size_t _n, float* _out) {
    if (_values.size() < _from + _n)
        return false;
    for (size_t i = 0; i < _n; i++)
        if (!parseNumber(_values[_from + i], _out[i]))
            return false;
    return true;
}

void printVec(const glm::vec3& _v) {
    std::cout << _v.x << ',' << _v.y << ',' << _v.z << std::endl;
}

// Column-major, comma separated: the same layout `model,<name>,matrix,...` reads.
void printMat(const glm::mat4& _m) {
    const float* p = glm::value_ptr(_m);
    for (int i = 0; i < 16; i++)
        std::cout << p[i] << (i < 15 ? "," : "\n");
}

int parseToggle(const std::string& _value, int _current) {
    bool on;
    if (vera::parseBool(_value, on))
        return on ? 1 : 0;
    if (_value == "toggle")
        return _current == 0 ? 1 : 0;
    return -2;
}

}

bool SceneRender::keyMatches(const std::string& _key, const std::string& _modelName) const {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    if (_key == _modelName)
        return true;
    std::map<std::string, std::vector<std::string> >::const_iterator g = m_model_groups.find(_key);
    if (g == m_model_groups.end())
        return false;
    return std::find(g->second.begin(), g->second.end(), _modelName) != g->second.end();
}

// Keys of m_model_props that target _modelName: its file group first, then
// the exact model name.
std::vector<std::string> SceneRender::matchingPropKeys(const std::string& _modelName) const {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    std::vector<std::string> groups, exact;
    for (ModelPropsMap::const_iterator it = m_model_props.begin(); it != m_model_props.end(); ++it) {
        if (it->first == _modelName)
            exact.push_back(it->first);
        else if (keyMatches(it->first, _modelName))
            groups.push_back(it->first);
    }
    groups.insert(groups.end(), exact.begin(), exact.end());
    return groups;
}

bool SceneRender::isModelVisible(const vera::Model* _model) const {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    if (m_model_props.empty())
        return true;
    std::vector<std::string> keys = matchingPropKeys(_model->getName());
    for (size_t i = 0; i < keys.size(); i++)
        if (m_model_props.at(keys[i]).visible == 0)
            return false;
    return true;
}

bool SceneRender::isModelTransparent(const vera::Model* _model) const {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    if (m_model_props.empty())
        return false;
    std::vector<std::string> keys = matchingPropKeys(_model->getName());
    // most specific key that sets it wins
    for (size_t i = keys.size(); i-- > 0; ) {
        int t = m_model_props.at(keys[i]).transparent;
        if (t != -1)
            return t == 1;
    }
    return false;
}

void SceneRender::applyModelProps(Uniforms& _uniforms) {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    if (m_model_props.empty())
        return;

    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
        std::vector<std::string> keys = matchingPropKeys(it->second->getName());
        if (keys.empty())
            continue;   // untouched models keep whatever transform they were loaded with

        glm::mat4 m(1.0f);
        for (size_t i = 0; i < keys.size(); i++) {
            const ModelProps& props = m_model_props[keys[i]];
            m = m * props.local();
            for (vera::DefinesMap_cit d = props.defines.begin(); d != props.defines.end(); ++d)
                it->second->addDefine(d->first, d->second);     // no-op (no recompile) if already there
        }
        it->second->setTransformMatrix(m);
        it->second->bChange = true;
    }
}

void SceneRender::resetModelProps(Uniforms& _uniforms) {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
        std::vector<std::string> keys = matchingPropKeys(it->second->getName());
        if (keys.empty())
            continue;
        for (size_t i = 0; i < keys.size(); i++) {
            const ModelProps& props = m_model_props[keys[i]];
            for (vera::DefinesMap_cit d = props.defines.begin(); d != props.defines.end(); ++d)
                it->second->delDefine(d->first);
        }
        it->second->setTransformMatrix(glm::mat4(1.0f));
        it->second->bChange = true;
    }
    m_model_props.clear();
    m_model_textures_dirty = true;
    updateBounds(_uniforms);
    m_origin.bChange = true;
    vera::flagChange();
}

void SceneRender::setModelGroup(const std::string& _name, const std::vector<std::string>& _models) {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    m_model_groups[_name] = _models;
}

void SceneRender::clearModelGroups() {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    m_model_groups.clear();
}

void SceneRender::feedModelProps(vera::Model* _model, vera::Shader* _shader) {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    if (m_model_props.empty() || _shader == nullptr)
        return;

    std::vector<std::string> keys = matchingPropKeys(_model->getName());
    if (keys.empty())
        return;

    // Group (file) values first, the exact model's override them
    std::map<std::string, std::string> textures;
    std::map<std::string, std::vector<float> > values;
    for (size_t k = 0; k < keys.size(); k++) {
        const ModelProps& props = m_model_props[keys[k]];
        for (std::map<std::string, std::string>::const_iterator t = props.textures.begin(); t != props.textures.end(); ++t)
            textures[t->first] = t->second;
        for (std::map<std::string, std::vector<float> >::const_iterator u = props.uniforms.begin(); u != props.uniforms.end(); ++u)
            values[u->first] = u->second;
    }

    // Load every texture first, bind them after: Texture::load() binds the new
    // texture to the *active* unit, which would be the unit just given to the
    // previous sampler -- interleaving the two made the first frames sample
    // the wrong image (e.g. u_alignedTex showing the index map).
    for (std::map<std::string, std::string>::iterator t = textures.begin(); t != textures.end(); ++t) {
        if (m_model_textures.find(t->second) != m_model_textures.end())
            continue;
        // First use: load it here, on the render thread (GL context)
        vera::Texture* tex = new vera::Texture();
        if (!tex->load(t->second, textureFlip)) {
            std::cerr << "Error: can't load texture " << t->second << " for model " << _model->getName() << std::endl;
            delete tex;
            tex = nullptr;      // remembered, so it doesn't retry every frame
        }
        m_model_textures[t->second] = tex;
    }

    for (std::map<std::string, std::string>::iterator t = textures.begin(); t != textures.end(); ++t) {
        std::map<std::string, vera::Texture*>::iterator c = m_model_textures.find(t->second);
        if (c == m_model_textures.end() || c->second == nullptr)
            continue;
        _shader->setUniformTexture(t->first, c->second, _shader->textureIndex++);
        _shader->setUniform(t->first + "Resolution", float(c->second->getWidth()), float(c->second->getHeight()));
    }

    for (std::map<std::string, std::vector<float> >::iterator u = values.begin(); u != values.end(); ++u) {
        const std::vector<float>& v = u->second;
        if (v.size() == 1)          _shader->setUniform(u->first, v[0]);
        else if (v.size() == 2)     _shader->setUniform(u->first, v[0], v[1]);
        else if (v.size() == 3)     _shader->setUniform(u->first, v[0], v[1], v[2]);
        else if (v.size() == 4)     _shader->setUniform(u->first, v[0], v[1], v[2], v[3]);
        else if (v.size() == 9)     _shader->setUniform(u->first, glm::make_mat3(v.data()));
        else if (v.size() == 16)    _shader->setUniform(u->first, glm::make_mat4(v.data()));
    }
}

// Free per-model textures no model property references any more. Render
// thread only (GL calls); runs after a texture/reset command flagged it.
void SceneRender::collectModelTextures() {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    if (!m_model_textures_dirty)
        return;
    m_model_textures_dirty = false;

    std::set<std::string> used;
    for (ModelPropsMap::const_iterator it = m_model_props.begin(); it != m_model_props.end(); ++it)
        for (std::map<std::string, std::string>::const_iterator t = it->second.textures.begin(); t != it->second.textures.end(); ++t)
            used.insert(t->second);

    for (std::map<std::string, vera::Texture*>::iterator c = m_model_textures.begin(); c != m_model_textures.end(); ) {
        if (used.count(c->first) == 0) {
            if (c->second) {
                c->second->clear();
                delete c->second;
            }
            c = m_model_textures.erase(c);
        }
        else
            ++c;
    }
}

void SceneRender::updateBounds(Uniforms& _uniforms) {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    vera::BoundingBox bbox;
    bool any = false;
    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
        if (!isModelVisible(it->second))
            continue;
        const vera::BoundingBox& b = it->second->getBoundingBox();
        if (b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z)
            continue;   // empty
        const glm::mat4& m = it->second->getTransformMatrix();
        for (int c = 0; c < 8; c++) {
            glm::vec3 p((c & 1) ? b.max.x : b.min.x,
                        (c & 2) ? b.max.y : b.min.y,
                        (c & 4) ? b.max.z : b.min.z);
            bbox.expand( glm::vec3(m * glm::vec4(p, 1.0f)) );
        }
        any = true;
    }

    if (!any) {
        bbox.clean();
        bbox.expand(glm::vec3(0.0f));
    }
    m_casters = bbox;

    m_area = glm::max(0.5f, glm::max(glm::length(bbox.min), glm::length(bbox.max)));
    m_center = 0.5f * (bbox.min + bbox.max);
    m_floor_height = bbox.min.y;
}

// A malformed `model,...` line: report it and swallow it, otherwise
// commandsRun() would hand it to Uniforms::parseLine() and silently define a
// uniform called "model".
static bool badModelCommand(const std::string& _line) {
    std::cerr << "Error: can't parse \"" << _line << "\" (see help,model)" << std::endl;
    return true;
}

bool SceneRender::modelCommand(Uniforms& _uniforms, const std::string& _line) {
    std::lock_guard<std::recursive_mutex> lock(m_props_mutex);
    if (_line == "models") {
        for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it)
            std::cout << it->second->getName() << std::endl;
        return true;
    }

    std::vector<std::string> values = vera::split(_line, ',');
    if (values.size() < 2 || values[0] != "model")
        return false;

    // Same normalisation vera::Model::setName() applies, so "Skull-B" targets "skull_b".
    const std::string name = vera::toLower( vera::toUnderscore( vera::purifyString(values[1]) ) );

    std::vector<vera::Model*> matched;
    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it)
        if (keyMatches(name, it->second->getName()))
            matched.push_back(it->second);
    ModelPropsMap::iterator found = m_model_props.find(name);
    const bool hasProps = found != m_model_props.end();

    // model,<name> : info
    if (values.size() == 2) {
        if (matched.empty() && !hasProps) {
            std::cerr << "Error: no model or model properties named " << name << " (see models)" << std::endl;
            return true;
        }
        for (size_t i = 0; i < matched.size(); i++) {
            std::cout << matched[i]->getName() << (matched[i]->getGsplat() ? " (gsplat)" : "") << std::endl;
            matched[i]->printVboInfo();
            std::cout << "Defines:" << std::endl;
            matched[i]->printDefines();
            std::cout << "Transform:" << std::endl;
            printMat(matched[i]->getTransformMatrix());
            std::vector<std::string> keys = matchingPropKeys(matched[i]->getName());
            for (size_t k = 0; k < keys.size(); k++) {
                const ModelProps& p = m_model_props[keys[k]];
                for (std::map<std::string, std::string>::const_iterator t = p.textures.begin(); t != p.textures.end(); ++t)
                    std::cout << "Texture: " << t->first << " " << t->second << (keys.size() > 1 ? " (" + keys[k] + ")" : "") << std::endl;
                for (std::map<std::string, std::vector<float> >::const_iterator u = p.uniforms.begin(); u != p.uniforms.end(); ++u)
                    std::cout << "Uniform: " << u->first << " (" << u->second.size() << " values)" << (keys.size() > 1 ? " (" + keys[k] + ")" : "") << std::endl;
            }
            std::cout << "Visible: " << (isModelVisible(matched[i]) ? "on" : "off")
                      << ", transparent: " << (isModelTransparent(matched[i]) ? "on" : "off") << std::endl;
        }
        if (matched.empty())
            std::cout << name << ": no model loaded yet (properties are kept and applied on load)" << std::endl;
        return true;
    }

    const std::string& prop = values[2];
    ModelProps current = hasProps ? found->second : ModelProps();

    // Legacy: model,<name>,<x>,<y>,<z>
    float legacy[3];
    if (values.size() == 5 && parseNumbers(values, 2, 3, legacy)) {
        current.position = glm::vec3(legacy[0], legacy[1], legacy[2]);
        m_model_props[name] = current;
    }

    // Loading geometry is handled by glslViewer itself (it owns the file list)
    else if (prop == "load")
        return false;

    else if (prop == "position") {
        float v[3];
        if (values.size() == 3) { printVec(current.position); return true; }
        if (values.size() != 6 || !parseNumbers(values, 3, 3, v)) return badModelCommand(_line);
        current.position = glm::vec3(v[0], v[1], v[2]);
        m_model_props[name] = current;
    }

    // rotation,<rx>,<ry>,<rz>        Euler degrees, XYZ order (R = Rx * Ry * Rz, same as three.js' default)
    // rotation,<qx>,<qy>,<qz>,<qw>   quaternion
    else if (prop == "rotation") {
        float v[4];
        if (values.size() == 3) {
            const glm::quat& q = current.rotation;
            std::cout << q.x << ',' << q.y << ',' << q.z << ',' << q.w << std::endl;
            return true;
        }
        if (values.size() == 6 && parseNumbers(values, 3, 3, v)) {
            current.rotation =  glm::angleAxis(glm::radians(v[0]), glm::vec3(1.0f, 0.0f, 0.0f)) *
                                glm::angleAxis(glm::radians(v[1]), glm::vec3(0.0f, 1.0f, 0.0f)) *
                                glm::angleAxis(glm::radians(v[2]), glm::vec3(0.0f, 0.0f, 1.0f));
        }
        else if (values.size() == 7 && parseNumbers(values, 3, 4, v)) {
            glm::quat q(v[3], v[0], v[1], v[2]);   // glm: (w, x, y, z)
            if (glm::length(q) < 1e-8f) return badModelCommand(_line);
            current.rotation = glm::normalize(q);
        }
        else
            return badModelCommand(_line);
        m_model_props[name] = current;
    }

    else if (prop == "scale") {
        float v[3];
        if (values.size() == 3) { printVec(current.scale); return true; }
        if (values.size() == 4 && parseNumbers(values, 3, 1, v))
            current.scale = glm::vec3(v[0]);
        else if (values.size() == 6 && parseNumbers(values, 3, 3, v))
            current.scale = glm::vec3(v[0], v[1], v[2]);
        else
            return badModelCommand(_line);
        m_model_props[name] = current;
    }

    // matrix,<16 floats column-major>: the base transform, applied before scale/rotation/position.
    else if (prop == "matrix") {
        float v[16];
        if (values.size() == 3) { printMat(current.base); return true; }
        if (values.size() == 4 && (values[3] == "identity" || values[3] == "reset"))
            current.base = glm::mat4(1.0f);
        else if (values.size() == 19 && parseNumbers(values, 3, 16, v))
            current.base = glm::make_mat4(v);
        else
            return badModelCommand(_line);
        m_model_props[name] = current;
    }

    // transform: the final model matrix of every matched model (read only)
    else if (prop == "transform") {
        if (values.size() != 3 || matched.empty()) return badModelCommand(_line);
        for (size_t i = 0; i < matched.size(); i++) {
            if (matched.size() > 1)
                std::cout << matched[i]->getName() << ": ";
            printMat(matched[i]->getTransformMatrix());
        }
        return true;
    }

    else if (prop == "define") {
        if (values.size() == 3) {
            for (vera::DefinesMap_cit d = current.defines.begin(); d != current.defines.end(); ++d)
                std::cout << "#define " << d->first << " " << d->second << std::endl;
            return true;
        }
        if (values.size() < 4) return badModelCommand(_line);
        const std::string key = vera::toUpper( vera::toUnderscore( vera::purifyString(values[3]) ) );
        // The value is the rest of the line, commas included: define,TINT,vec3(1.0,0.4,0.4)
        std::string value = "";
        for (size_t i = 4; i < values.size(); i++)
            value += (i > 4 ? "," : "") + values[i];
        current.defines[key] = value;     // applyModelProps() adds/updates it on the models
        m_model_props[name] = current;
    }

    else if (prop == "undefine") {
        if (values.size() != 4) return badModelCommand(_line);
        const std::string key = vera::toUpper( vera::toUnderscore( vera::purifyString(values[3]) ) );
        current.defines.erase(key);
        for (size_t i = 0; i < matched.size(); i++)
            matched[i]->delDefine(key);
        m_model_props[name] = current;
    }

    // texture,<u_name>,<path>: this model samples <path> as <u_name> (overrides a scene texture of that name)
    else if (prop == "texture") {
        if (values.size() == 3) {
            for (std::map<std::string, std::string>::const_iterator t = current.textures.begin(); t != current.textures.end(); ++t)
                std::cout << t->first << "," << t->second << std::endl;
            return true;
        }
        if (values.size() < 5) return badModelCommand(_line);
        std::string path = values[4];
        for (size_t i = 5; i < values.size(); i++)
            path += "," + values[i];    // tolerate commas in the path
        current.textures[values[3]] = path;
        m_model_props[name] = current;
        m_model_textures_dirty = true;
    }

    else if (prop == "untexture") {
        if (values.size() != 4) return badModelCommand(_line);
        current.textures.erase(values[3]);
        m_model_props[name] = current;
        m_model_textures_dirty = true;
    }

    // uniform,<u_name>,<v1>[,...]: 1-4 values (float/vec2/vec3/vec4), 9 (mat3) or 16 (mat4, column-major)
    else if (prop == "uniform") {
        if (values.size() == 3) {
            for (std::map<std::string, std::vector<float> >::const_iterator u = current.uniforms.begin(); u != current.uniforms.end(); ++u) {
                std::cout << u->first;
                for (size_t i = 0; i < u->second.size(); i++)
                    std::cout << "," << u->second[i];
                std::cout << std::endl;
            }
            return true;
        }
        if (values.size() < 5) return badModelCommand(_line);
        size_t n = values.size() - 4;
        if (!(n <= 4 || n == 9 || n == 16)) return badModelCommand(_line);
        std::vector<float> v(n);
        if (!parseNumbers(values, 4, n, v.data())) return badModelCommand(_line);
        current.uniforms[values[3]] = v;
        m_model_props[name] = current;
    }

    else if (prop == "ununiform") {
        if (values.size() != 4) return badModelCommand(_line);
        current.uniforms.erase(values[3]);
        m_model_props[name] = current;
    }

    else if (prop == "visible" || prop == "transparent") {
        int& flag = (prop == "visible") ? current.visible : current.transparent;
        if (values.size() == 3) {
            bool on = (prop == "visible") ? (flag != 0) : (flag == 1);
            std::cout << (on ? "on" : "off") << std::endl;
            return true;
        }
        if (values.size() != 4) return badModelCommand(_line);
        int v = parseToggle(values[3], (prop == "visible") ? (flag != 0 ? 1 : 0) : (flag == 1 ? 1 : 0));
        if (v == -2) return badModelCommand(_line);
        flag = v;
        m_model_props[name] = current;
    }

    // reset: forget everything set on <name> (transform back to identity, its defines removed)
    else if (prop == "reset") {
        if (values.size() != 3) return badModelCommand(_line);
        if (hasProps) {
            for (size_t i = 0; i < matched.size(); i++) {
                for (vera::DefinesMap_cit d = found->second.defines.begin(); d != found->second.defines.end(); ++d)
                    matched[i]->delDefine(d->first);
                matched[i]->setTransformMatrix(glm::mat4(1.0f));
                matched[i]->bChange = true;
            }
            m_model_props.erase(found);
            m_model_textures_dirty = true;
        }
    }

    else
        return badModelCommand(_line);

    // Setters: push the new state onto the loaded models right away.
    applyModelProps(_uniforms);
    updateBounds(_uniforms);
    m_origin.bChange = true;
    vera::flagChange();
    return true;
}

void SceneRender::uniformsInit(Uniforms& _uniforms) {
    if (!m_uniforms_loaded) {
        // ADD UNIFORMS
        //
        _uniforms.functions["u_area"] = UniformFunction("float", [this](vera::Shader& _shader) {
            _shader.setUniform("u_area", m_area);
        },
        [this]() { return vera::toString(m_area); });

        _uniforms.functions["u_scene"] = UniformFunction("sampler2D", [this](vera::Shader& _shader) {
            if (renderFbo.getTextureId())
                _shader.setUniformTexture("u_scene", &renderFbo, _shader.textureIndex++ );
        });

        _uniforms.functions["u_sceneDepth"] = UniformFunction("sampler2D", [this](vera::Shader& _shader) {
            if (renderFbo.getTextureId())
                _shader.setUniformDepthTexture("u_sceneDepth", &renderFbo, _shader.textureIndex++ );
        });

        _uniforms.functions["u_sceneNormal"] = UniformFunction("sampler2D", [this](vera::Shader& _shader) {
            if (normalFbo.getTextureId())
                _shader.setUniformTexture("u_sceneNormal", &normalFbo, _shader.textureIndex++ );
        });

        _uniforms.functions["u_scenePosition"] = UniformFunction("sampler2D", [this](vera::Shader& _shader) {
            if (positionFbo.getTextureId())
                _shader.setUniformTexture("u_scenePosition", &positionFbo, _shader.textureIndex++ );
        });

        // SSAO data (https://learnopengl.com/Advanced-Lighting/SSAO)
        //
        std::uniform_real_distribution<float> randomFloats(0.0, 1.0); // random floats between [0.0, 1.0]
        std::default_random_engine generator;

        for (size_t i = 0; i < 64; ++i) {
            glm::vec3 sample(   randomFloats(generator) * 2.0 - 1.0, 
                                randomFloats(generator) * 2.0 - 1.0, 
                                randomFloats(generator) );

            sample = glm::normalize(sample);
            float scale = (float)i / 64.0;
            scale   = vera::lerp(0.1f, 1.0f, scale * scale);
            sample *= scale;
            m_ssaoSamples[i] = sample;
        }

        _uniforms.functions["u_ssaoSamples"] = UniformFunction("vec3", [this](vera::Shader& _shader) {
            _shader.setUniform("u_ssaoSamples", m_ssaoSamples, 64 );
        });

        for (size_t i = 0; i < 16; i++) {
            m_ssaoNoise[i] = glm::vec3( randomFloats(generator) * 2.0 - 1.0, 
                                        randomFloats(generator) * 2.0 - 1.0, 
                                        0.0f );
        }

        _uniforms.functions["u_ssaoNoise"] = UniformFunction("vec3", [this](vera::Shader& _shader) {
            _shader.setUniform("u_ssaoNoise", m_ssaoNoise, 16 );
        });
        m_uniforms_loaded = false;
    }
}

void SceneRender::addDefine(const std::string& _define, const std::string& _value) {
    m_background_shader.addDefine(_define, _value);
    m_floor.addDefine(_define, _value);

    for (size_t i = 0; i < m_devlook_spheres.size(); i++)
        m_devlook_spheres[i]->getShader()->addDefine(_define, _value);

    for (size_t i = 0; i < m_devlook_billboards.size(); i++)
        m_devlook_billboards[i]->getShader()->addDefine(_define, _value);
}

void SceneRender::delDefine(const std::string& _define) {
    m_background_shader.delDefine(_define);
    m_floor.delDefine(_define);
}

void SceneRender::printDefines() {
    if (m_background) {
        std::cout << "." << std::endl;
        std::cout << "| BACKGROUND" << std::endl;
        std::cout << "+------------- " << std::endl;
        m_background_shader.printDefines();
    }

    if (m_floor_subd >= 0) {
        std::cout << "." << std::endl;
        std::cout << "| FLOOR" << std::endl;
        std::cout << "+------------- " << std::endl;
        m_floor.getShader()->printDefines();
    }

    for (size_t i = 0; i < m_devlook_spheres.size(); i++) {
        std::cout << "." << std::endl;
        std::cout << "| DEVLOOK SPHERE " << i << std::endl;
        std::cout << "+------------- " << std::endl;
        m_devlook_spheres[i]->getShader()->printDefines();
    }

    for (size_t i = 0; i < m_devlook_billboards.size(); i++) {
        std::cout << "." << std::endl;
        std::cout << "| DEVLOOK BILLBOARD " << i << std::endl;
        std::cout << "+------------- " << std::endl;
        m_devlook_billboards[i]->getShader()->printDefines();
    }
}

bool SceneRender::loadScene(Uniforms& _uniforms) {
    vera::cleanLabels();

    // Re-apply per-model transforms/defines/flags (models may have just been
    // (re)created by a load) before measuring the scene.
    applyModelProps(_uniforms);

    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it)
        vera::addLabel( it->second->getName(), it->second, vera::LABEL_UP, 30.0f);

    // Calculate the total area (from the transformed bounding boxes; also sets m_floor_height)
    updateBounds(_uniforms);
    m_origin.bChange = true;
    
    // Floor
    m_floor.addDefine("FLOOR");
    m_floor.addDefine("MODEL_VERTEX_COLOR", "v_color");
    m_floor.addDefine("MODEL_VERTEX_NORMAL", "v_normal");
    m_floor.addDefine("MODEL_VERTEX_TEXCOORD","v_texcoord");
    // m_floor.setShader(vera::getDefaultSrc(vera::FRAG_DEFAULT_SCENE), vera::getDefaultSrc(vera::VERT_DEFAULT_SCENE));

    // Cubemap
    m_cubemap_shader.setSource(vera::getDefaultSrc(vera::FRAG_CUBEMAP), vera::getDefaultSrc(vera::VERT_CUBEMAP));

    // Light. Use find() rather than operator[] -- a scene that brought its own
    // lights (e.g. a glTF) may not have a "default" key, and operator[] would
    // silently insert a null Light* that later code dereferences.
    {
        vera::LightsMap::iterator lit = _uniforms.lights.find("default");
        if (lit == _uniforms.lights.end())
            lit = _uniforms.lights.begin();
        if (lit != _uniforms.lights.end())
            vera::addLabel("u_light", lit->second, vera::LABEL_DOWN, 30.0f);
    }
    m_lightUI_shader.setSource(vera::getDefaultSrc(vera::FRAG_LIGHT), vera::getDefaultSrc(vera::VERT_LIGHT));

    return true;
}

bool SceneRender::clearScene() {
    m_floor.clear();
    m_floor_subd = -1;
    m_floor_height = 0.0;
    m_origin.setPosition(glm::vec3(0.0f, 0.0f, 0.0f));
    return true;
}

void SceneRender::setShaders(Uniforms& _uniforms, const std::string& _fragmentShader, const std::string& _vertexShader) {
    // Background
    m_background = checkBackground(_fragmentShader);
    if (m_background) {
        // Specific defines for this buffer
        m_background_shader.addDefine("BACKGROUND");
        m_background_shader.setLabel("background");
        m_background_shader.setSource(_fragmentShader, vera::getDefaultSrc(vera::VERT_BILLBOARD));
        m_background_shader.addDefine("GLSLVIEWER", vera::toString(GLSLVIEWER_VERSION_MAJOR) + vera::toString(GLSLVIEWER_VERSION_MINOR) + vera::toString(GLSLVIEWER_VERSION_PATCH) );
    }

    bool position_buffer = findId(_fragmentShader, "u_scenePosition;");
    bool normal_buffer = findId(_fragmentShader, "u_sceneNormal;");
    // If the user's own fragment shader provides a SCENE_BUFFER_POSITION /
    // SCENE_BUFFER_NORMAL branch (like the numbered u_sceneBufferN buffers), we
    // render that G-buffer with their frag+vert shaders (matching define set)
    // instead of the built-in default. Otherwise we fall back to FRAG_POSITION/
    // FRAG_NORMAL.
    bool position_buffer_custom = position_buffer && findId(_fragmentShader, "SCENE_BUFFER_POSITION");
    bool normal_buffer_custom   = normal_buffer   && findId(_fragmentShader, "SCENE_BUFFER_NORMAL");
    m_position_buffer_custom = position_buffer_custom;
    m_normal_buffer_custom   = normal_buffer_custom;
    m_shadows = findId(_fragmentShader, "u_lightShadowMap;");
    m_buffers_total = std::max( countSceneBuffers(_vertexShader),
                                countSceneBuffers(_fragmentShader) );

    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
        it->second->setShader( _fragmentShader, _vertexShader);

        if (m_shadows)
            it->second->setBufferShader("shadow", vera::getDefaultSrc(vera::FRAG_ERROR), _vertexShader);

        if (position_buffer) {
            if (position_buffer_custom) {
                it->second->setBufferShader("position", _fragmentShader, _vertexShader);
                it->second->getBufferShader("position")->delDefine("FLOOR");
                it->second->getBufferShader("position")->addDefine("SCENE_BUFFER_POSITION");
            }
            else
                it->second->setBufferShader("position", vera::getDefaultSrc(vera::FRAG_POSITION), _vertexShader);
        }

        if (normal_buffer) {
            if (normal_buffer_custom) {
                it->second->setBufferShader("normal", _fragmentShader, _vertexShader);
                it->second->getBufferShader("normal")->delDefine("FLOOR");
                it->second->getBufferShader("normal")->addDefine("SCENE_BUFFER_NORMAL");
            }
            else
                it->second->setBufferShader("normal", vera::getDefaultSrc(vera::FRAG_NORMAL), _vertexShader);
        }

        for (size_t i = 0; i < m_buffers_total; i++) {
            std::string bufferName = "u_sceneBuffer" + vera::toString(i);
            it->second->setBufferShader(bufferName, _fragmentShader, _vertexShader);
            it->second->getBufferShader(bufferName)->delDefine("FLOOR");
            it->second->getBufferShader(bufferName)->addDefine("SCENE_BUFFER_" + vera::toString(i));
        }
    }

    // Floor
    bool thereIsFloorDefine = checkFloor(_fragmentShader) || checkFloor(_vertexShader);
    if (thereIsFloorDefine) {
        if (m_floor.getVbo() == nullptr) {
            m_floor.setName("FLOOR");
            m_floor.setGeom( vera::planeMesh(1.0f, 1.0f, 2, 2) );
        }

        m_floor.setShader(_fragmentShader, _vertexShader);

        // Don't auto-show the floor for COLMAP scenes: their world frame/scale
        // comes from a photogrammetry reconstruction, so a synthetic ground
        // plane at y=bbox.min just floats through the scene. (A user can still
        // turn it on explicitly with the "floor" command.)
        if (m_floor_subd == -1 && !_uniforms.isColmapFrame())
            m_floor_subd_target = 0;

        if (m_shadows) 
            m_floor.setBufferShader("shadow", vera::getDefaultSrc(vera::FRAG_ERROR), _vertexShader);

        if (position_buffer) {
            if (position_buffer_custom) {
                m_floor.setBufferShader("position", _fragmentShader, _vertexShader);
                m_floor.getBufferShader("position")->addDefine("FLOOR");
                m_floor.getBufferShader("position")->addDefine("SCENE_BUFFER_POSITION");
            }
            else
                m_floor.setBufferShader("position", vera::getDefaultSrc(vera::FRAG_POSITION), _vertexShader);
        }

        if (normal_buffer) {
            if (normal_buffer_custom) {
                m_floor.setBufferShader("normal", _fragmentShader, _vertexShader);
                m_floor.getBufferShader("normal")->addDefine("FLOOR");
                m_floor.getBufferShader("normal")->addDefine("SCENE_BUFFER_NORMAL");
            }
            else
                m_floor.setBufferShader("normal", vera::getDefaultSrc(vera::FRAG_NORMAL), _vertexShader);
        }

        for (size_t i = 0; i < m_buffers_total; i++) {
            std::string bufferName = "u_sceneBuffer" + vera::toString(i);
            m_floor.setBufferShader(bufferName, _fragmentShader, _vertexShader);
            m_floor.getBufferShader(bufferName)->addDefine("FLOOR");
            m_floor.getBufferShader(bufferName)->addDefine("SCENE_BUFFER_" + vera::toString(i));
        }
    }

    // DevLook
    int devLookSpheres = countDevLookSpheres(_fragmentShader);
    if (devLookSpheres != m_devlook_spheres.size()) {
        m_devlook_spheres.clear();

        for (int i = 0; i < devLookSpheres; i++) {
            m_devlook_spheres.push_back( new vera::Model("DEVLOOK_SPHERE_" + vera::toString(i), vera::sphereMesh(24)) );

            m_devlook_spheres[i]->setShader(_fragmentShader, vera::getDefaultSrc(vera::VERT_DEVLOOK_SPHERE));
            m_devlook_spheres[i]->getShader()->addDefine("DEVLOOK_SPHERE_" + vera::toString(i));
            m_devlook_spheres[i]->getShader()->addDefine("DEVLOOK_Y_OFFSET", 0.8 - i * 0.35);
        }
    }
    else if (devLookSpheres > 0)
        for (int i = 0; i < devLookSpheres; i++)
            m_devlook_spheres[i]->setShader(_fragmentShader, vera::getDefaultSrc(vera::VERT_DEVLOOK_SPHERE));

    int devLookBillboards = countDevLookBillboards(_fragmentShader);
    if (devLookBillboards != m_devlook_billboards.size()) {
        m_devlook_billboards.clear();

        for (int i = 0; i < devLookBillboards; i++) {
            m_devlook_billboards.push_back( new vera::Model("DEVLOOK_BILLBOARD_" + vera::toString(i), vera::planeMesh(1.0f, 1.0f, 2, 2)) );

            m_devlook_billboards[i]->setShader(_fragmentShader, vera::getDefaultSrc(vera::VERT_DEVLOOK_BILLBOARD));
            m_devlook_billboards[i]->getShader()->addDefine("DEVLOOK_BILLBOARD_" + vera::toString(i));
            m_devlook_billboards[i]->getShader()->addDefine("DEVLOOK_Y_OFFSET", 0.8 - m_devlook_spheres.size() * 0.35 - i * 0.325);
        }
    }
    else if (devLookBillboards > 0)
        for (int i = 0; i < devLookBillboards; i++)
            m_devlook_billboards[i]->setShader(_fragmentShader, vera::getDefaultSrc(vera::VERT_DEVLOOK_BILLBOARD));

}

void SceneRender::updateBuffers(Uniforms& _uniforms, int _width, int _height) {
    vera::FboType type = _uniforms.functions["u_sceneDepth"].present ? vera::COLOR_DEPTH_TEXTURES : vera::COLOR_TEXTURE_DEPTH_BUFFER;

    if (!renderFbo.isAllocated() ||
        renderFbo.getType() != type || 
        renderFbo.getWidth() != _width || renderFbo.getHeight() != _height )
        renderFbo.allocate(_width, _height, type);

    if (_uniforms.functions["u_sceneNormal"].present &&
        (   !normalFbo.isAllocated() ||
            normalFbo.getWidth() != _width || normalFbo.getHeight() != _height ) )
        normalFbo.allocate(_width, _height, vera::GBUFFER_TEXTURE);

    if (_uniforms.functions["u_scenePosition"].present &&
        (   !positionFbo.isAllocated() || 
            positionFbo.getWidth() != _width || positionFbo.getHeight() != _height ) )
        positionFbo.allocate(_width, _height, vera::GBUFFER_TEXTURE);

    for (size_t i = 0; i < buffersFbo.size(); i++)
        if ( !buffersFbo[i]->isAllocated() ||
            buffersFbo[i]->getWidth() != _width || buffersFbo[i]->getHeight() != _height)
            buffersFbo[i]->allocate(_width, _height, vera::GBUFFER_TEXTURE);
}

void SceneRender::printBuffers() {
    for (size_t i = 0; i < buffersFbo.size(); i++)
        std::cout << "uniform sampler2D u_sceneBuffer" << i << ";" << std::endl;
}

void SceneRender::render(Uniforms& _uniforms) {
    collectModelTextures();

    // Render Background
    renderBackground(_uniforms);

    // Begining of DEPTH for 3D 
    if (m_depth_test)
        vera::setDepthTest(true);

    vera::blendMode(m_blend);

    if (_uniforms.activeCamera->bChange || m_origin.bChange) {
        vera::setCamera( _uniforms.activeCamera );
        vera::applyMatrix( m_origin.getTransformMatrix() );
    }

    TRACK_BEGIN("render:scene:floor")
    renderFloor(_uniforms );
    TRACK_END("render:scene:floor")

    vera::cullingMode(m_culling);

    // Two passes so opaque geometry, splats and transparent meshes compose
    // correctly when mixed. Splats alpha-blend with depth writes disabled (see
    // Gsplat::render), so they must be drawn AFTER opaque models: pass 0 draws
    // opaque meshes (which write depth), pass 1 draws the blended models --
    // splats and meshes flagged `model,<name>,transparent,on` (e.g. a bubble)
    // -- which depth-test against that depth so they're occluded behind meshes
    // and blend in front of them. Without this the map's alphabetical order
    // can draw a splat before a mesh, letting the opaque mesh paint over it.
    //
    // Pass 1 is sorted back to front by the distance from the camera to each
    // model's transformed bounding-box center. Each splat still sorts its own
    // gaussians, but two splats can't interleave theirs, so this is what makes
    // separate pieces of a collage layer correctly (it can't fix two splats
    // that interpenetrate).
    std::vector<vera::Model*> opaque;
    std::vector< std::pair<float, vera::Model*> > blended;
    const glm::vec3 camPos = _uniforms.activeCamera->getPosition();
    const glm::mat4 originM = m_origin.getTransformMatrix();
    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
        vera::Model* model = it->second;
        if (!isModelVisible(model))
            continue;
        if (model->getGsplat() != nullptr || isModelTransparent(model)) {
            const vera::BoundingBox& b = model->getBoundingBox();
            glm::vec3 c = 0.5f * (b.min + b.max);
            c = glm::vec3(originM * model->getTransformMatrix() * glm::vec4(c, 1.0f));
            glm::vec3 d = c - camPos;
            blended.push_back( std::make_pair(glm::dot(d, d), model) );
        }
        else
            opaque.push_back(model);
    }
    std::stable_sort(blended.begin(), blended.end(),
        [](const std::pair<float, vera::Model*>& a, const std::pair<float, vera::Model*>& b) { return a.first > b.first; });

    std::vector<vera::Model*> ordered = opaque;
    for (size_t i = 0; i < blended.size(); i++)
        ordered.push_back(blended[i].second);

    for (size_t m = 0; m < ordered.size(); m++) {
        vera::Model* model = ordered[m];
        const bool isSplat = model->getGsplat() != nullptr;
        const bool isTransparentMesh = !isSplat && m >= opaque.size();

        TRACK_BEGIN("render:scene:" + model->getName() )

        // Transparent meshes: blend, depth-test but don't write depth, so the
        // splats/meshes behind them (drawn earlier, back to front) show through.
        if (isTransparentMesh) {
            glDepthMask(GL_FALSE);
            if (m_blend == vera::BLEND_NONE)
                vera::blendMode(vera::BLEND_ALPHA);
        }

        // bind the shader
        model->getShader()->use();

        // Update Uniforms and textures variables to the shader
        _uniforms.feedTo( model->getShader(), true, true );

        // Pass special uniforms
        model->getShader()->setUniform( "u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * model->getTransformMatrix() );
        model->getShader()->setUniform( "u_modelMatrix", originM * model->getTransformMatrix() );
        model->getShader()->setUniform( "u_model", m_origin.getPosition() + m_floor.getPosition() );

        // This model's own textures/uniforms override the scene-wide ones
        feedModelProps(model, model->getShader());

        for (size_t i = 0; i < buffersFbo.size(); i++)
            model->getShader()->setUniformTexture("u_sceneBuffer" + vera::toString(i), buffersFbo[i], model->getShader()->textureIndex++);

        model->render();

        if (isTransparentMesh) {
            glDepthMask(GL_TRUE);
            if (m_blend == vera::BLEND_NONE)
                vera::blendMode(m_blend);
        }

        // Splats disable depth writes for their own (alpha-blended) color
        // draw above, so without this they'd never appear in u_sceneDepth
        // at all -- see Gsplat::renderDepth() for why this needs its own
        // pass rather than just enabling depth writes on the color draw.
        if (_uniforms.functions["u_sceneDepth"].present && isSplat)
            model->getGsplat()->renderDepth(_uniforms.activeCamera, model->getTransformMatrix());

        TRACK_END("render:scene:" + model->getName() )
    }

    TRACK_BEGIN("render:scene:devlook")
    renderDevLook(_uniforms);
    TRACK_END("render:scene:devlook")

    if (m_depth_test)
        vera::setDepthTest(false);

    if (m_blend != 0)
        vera::blendMode(vera::BLEND_ALPHA);

    if (m_culling != 0)
        vera::cullingMode(vera::CULL_NONE);
}

void SceneRender::renderNormalBuffer(Uniforms& _uniforms) {
    if (!normalFbo.isAllocated())
        return;

    normalFbo.bind();

    // Begining of DEPTH for 3D 
    if (m_depth_test)
        vera::setDepthTest(true);

    if (_uniforms.activeCamera->bChange || m_origin.bChange) {
        vera::setCamera( _uniforms.activeCamera );
        vera::applyMatrix( m_origin.getTransformMatrix() );
    }

    vera::Shader* normalShader = nullptr;
    if (m_floor_subd_target >= 0) {
        normalShader = m_floor.getBufferShader("normal");
        if (normalShader != nullptr) {
            TRACK_BEGIN("render:sceneNormal:floor")
            normalShader->use();
            _uniforms.feedTo( normalShader, false );
            normalShader->setUniform("u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * m_floor.getTransformMatrix());
            normalShader->setUniform("u_model", m_origin.getPosition() + m_floor.getPosition() );
            normalShader->setUniform("u_modelMatrix", m_origin.getTransformMatrix() * m_floor.getTransformMatrix() );
            m_floor.render(normalShader);
            TRACK_END("render:sceneNormal:floor")
        } 
    }

    vera::cullingMode(m_culling);

    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
        if (!isModelVisible(it->second))
            continue;

        // Gaussian splats have no generic mesh path. By default they render
        // their own built-in normal-buffer shader. But when the user's shader
        // provides a SCENE_BUFFER_NORMAL branch, render the splat with that
        // shader instead (same borrowing path as the color pass in render()),
        // so a custom splat vertex/fragment shader drives the normal buffer.
        if (it->second->getGsplat() != nullptr) {
            TRACK_BEGIN("render:sceneNormal:" + it->second->getName() )
            vera::Shader* customNormal = m_normal_buffer_custom ? it->second->getBufferShader("normal") : nullptr;
            if (customNormal != nullptr) {
                customNormal->use();
                _uniforms.feedTo( customNormal, false );
                customNormal->setUniform( "u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * it->second->getTransformMatrix());
                customNormal->setUniform( "u_model", m_origin.getPosition() + it->second->getPosition() );
                customNormal->setUniform( "u_modelMatrix", m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
                feedModelProps(it->second, customNormal);
                it->second->getGsplat()->use( customNormal );
                it->second->getGsplat()->render( _uniforms.activeCamera, m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
            }
            else
                it->second->getGsplat()->renderNormal( _uniforms.activeCamera, m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
            TRACK_END("render:sceneNormal:" + it->second->getName() )
            continue;
        }

        normalShader = it->second->getBufferShader("normal");
        if (normalShader != nullptr) {
            TRACK_BEGIN("render:sceneNormal:" + it->second->getName() )

            // bind the shader
            normalShader->use();

            // Update Uniforms and textures variables to the shader
            _uniforms.feedTo( normalShader, false );

            // Pass special uniforms
            normalShader->setUniform( "u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * it->second->getTransformMatrix());
            normalShader->setUniform( "u_model", m_origin.getPosition() + it->second->getPosition() );
            normalShader->setUniform( "u_modelMatrix", m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
            feedModelProps(it->second, normalShader);
            it->second->render(normalShader);

            TRACK_END("render:sceneNormal:" + it->second->getName() )
        }
    }

    if (m_depth_test)
        vera::setDepthTest(false);

    if (m_culling != 0)
        vera::cullingMode(vera::CULL_NONE);

    normalFbo.unbind();
}

void SceneRender::renderPositionBuffer(Uniforms& _uniforms) {
    if (!positionFbo.isAllocated())
        return;

    positionFbo.bind();

    // Begining of DEPTH for 3D 
    if (m_depth_test)
        vera::setDepthTest(true);

    if (_uniforms.activeCamera->bChange || m_origin.bChange) {
        vera::setCamera( _uniforms.activeCamera );
        vera::applyMatrix( m_origin.getTransformMatrix() );
    }

    vera::Shader* positionShader = nullptr;
    if (m_floor_subd_target >= 0) {
        positionShader = m_floor.getBufferShader("position");
        if (positionShader != nullptr) {
            TRACK_BEGIN("render:scenePosition:floor")
            positionShader->use();
            _uniforms.feedTo( positionShader, false );
            positionShader->setUniform("u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() *  m_floor.getTransformMatrix() );
            positionShader->setUniform("u_model", m_origin.getPosition() + m_floor.getPosition() );
            positionShader->setUniform("u_modelMatrix", m_origin.getTransformMatrix() * m_floor.getTransformMatrix() );
            m_floor.render(positionShader);
            TRACK_END("render:scenePosition:floor")
        } 
    }

    vera::cullingMode(m_culling);

    for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
        if (!isModelVisible(it->second))
            continue;

        // When the user's shader provides a SCENE_BUFFER_POSITION branch, render
        // a splat with that shader (same borrowing path as the color pass), so a
        // custom splat vertex/fragment shader drives the position buffer.
        if (it->second->getGsplat() != nullptr && m_position_buffer_custom) {
            vera::Shader* customPosition = it->second->getBufferShader("position");
            if (customPosition != nullptr) {
                TRACK_BEGIN("render:scenePosition:" + it->second->getName() )
                customPosition->use();
                _uniforms.feedTo( customPosition, false );
                customPosition->setUniform( "u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * it->second->getTransformMatrix() );
                customPosition->setUniform( "u_model", m_origin.getPosition() + it->second->getPosition() );
                customPosition->setUniform( "u_modelMatrix", m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
                feedModelProps(it->second, customPosition);
                it->second->getGsplat()->use( customPosition );
                it->second->getGsplat()->render( _uniforms.activeCamera, m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
                TRACK_END("render:scenePosition:" + it->second->getName() )
            }
            continue;
        }

        positionShader = it->second->getBufferShader("position");
        if (positionShader != nullptr) {
            TRACK_BEGIN("render:scenePosition:" + it->second->getName() )

            // bind the shader
            positionShader->use();

            // Update Uniforms and textures variables to the shader
            _uniforms.feedTo( positionShader, false );

            // Pass special uniforms
            positionShader->setUniform( "u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() *  it->second->getTransformMatrix() );
            positionShader->setUniform( "u_model", m_origin.getPosition() + it->second->getPosition() );
            positionShader->setUniform( "u_modelMatrix", m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
            feedModelProps(it->second, positionShader);
            it->second->render(positionShader);

            TRACK_END("render:scenePosition:" + it->second->getName() )
        }
    }

    if (m_depth_test)
        vera::setDepthTest(false);

    if (m_culling != 0)
        vera::cullingMode(vera::CULL_NONE);

    positionFbo.unbind();
}

void SceneRender::renderBuffers(Uniforms& _uniforms) {
    if ( m_buffers_total != buffersFbo.size() ) {
        for (size_t i = 0; i < buffersFbo.size(); i++)
            delete buffersFbo[i];
        buffersFbo.clear();
        
        for (size_t i = 0; i < m_buffers_total; i++) {
            buffersFbo.push_back( new vera::Fbo() );

            // glm::vec2 size = glm::vec2(vera::getWindowWidth(), vera::getWindowHeight());
            // buffersFbo[i].fixed = getBufferSize(_fragmentShader, "u_sceneBuffer" + vera::toString(i), size);
            buffersFbo[i]->allocate(vera::getWindowWidth(), vera::getWindowHeight(), vera::GBUFFER_TEXTURE);
        }
    }

    vera::Shader* bufferShader = nullptr;
    for (size_t i = 0; i < buffersFbo.size(); i++) {
        if (!buffersFbo[i]->isAllocated())
            buffersFbo[i]->allocate(vera::getWindowWidth(), vera::getWindowHeight(), vera::GBUFFER_TEXTURE);
            // continue;;

        buffersFbo[i]->bind();
        std::string bufferName = "u_sceneBuffer" + vera::toString(i);

        // Begining of DEPTH for 3D 
        if (m_depth_test)
            vera::setDepthTest(true);

        if (_uniforms.activeCamera->bChange || m_origin.bChange) {
            vera::setCamera( _uniforms.activeCamera );
            vera::applyMatrix( m_origin.getTransformMatrix() );
        }

        if (m_floor_subd_target >= 0) {
            bufferShader = m_floor.getBufferShader(bufferName);
            if (bufferShader != nullptr) {
                    TRACK_BEGIN("render:"+bufferName+":floor")
                    bufferShader->use();
                    _uniforms.feedTo( bufferShader, false );
                    bufferShader->setUniform( "u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * m_floor.getTransformMatrix() );
                    bufferShader->setUniform( "u_model", m_origin.getPosition() + m_floor.getPosition() );
                    bufferShader->setUniform( "u_modelMatrix", m_origin.getTransformMatrix() * m_floor.getTransformMatrix() );
                    m_floor.render(bufferShader);
                    TRACK_END("render:"+bufferName+":floor")
                }
        }

        vera::cullingMode(m_culling);

        for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
            if (!isModelVisible(it->second))
                continue;

            bufferShader = it->second->getBufferShader(bufferName);

            if (bufferShader != nullptr) {
                TRACK_BEGIN("render:" + bufferName + ":" + it->second->getName())

                // bind the shader
                bufferShader->use();

                // Update Uniforms and textures variables to the shader
                _uniforms.feedTo( bufferShader, false );

                // Pass special uniforms
                bufferShader->setUniform( "u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * it->second->getTransformMatrix() );
                bufferShader->setUniform( "u_model", m_origin.getPosition() + it->second->getPosition() );
                bufferShader->setUniform( "u_modelMatrix", m_origin.getTransformMatrix() * it->second->getTransformMatrix() );
                feedModelProps(it->second, bufferShader);
                it->second->render(bufferShader);

                TRACK_END("render:" + bufferName + ":" + it->second->getName())
            }
        }

        if (m_depth_test)
            vera::setDepthTest(false);

        if (m_culling != 0)
            vera::cullingMode(vera::CULL_NONE);

        buffersFbo[i]->unbind();
    }
}

void SceneRender::renderShadowMap(Uniforms& _uniforms) {
    if (!m_shadows)
        return;

    TRACK_BEGIN("render:scene:shadowmap")

    // Shadow casters in world space
    const glm::mat4 originM = m_origin.getTransformMatrix();
    vera::BoundingBox casters;
    for (int c = 0; c < 8; c++) {
        glm::vec3 p((c & 1) ? m_casters.max.x : m_casters.min.x,
                    (c & 2) ? m_casters.max.y : m_casters.min.y,
                    (c & 4) ? m_casters.max.z : m_casters.min.z);
        casters.expand( glm::vec3(originM * glm::vec4(p, 1.0f)) );
    }

    bool cameraChange = _uniforms.activeCamera && _uniforms.activeCamera->bChange;

    for (vera::LightsMap::iterator lit = _uniforms.lights.begin(); lit != _uniforms.lights.end(); ++lit) {
        vera::Light* light = lit->second;
        bool cascades = light->needsCameraForShadows();
        if (!dynamicShadows && !light->bChange && !m_origin.bChange && !(cascades && cameraChange) && light->getShadowTilesTotal() > 0)
            continue;

        light->updateShadowMap(casters, _uniforms.activeCamera);

        for (int t = 0; t < light->getShadowTilesTotal(); t++) {
            light->bindShadowMap(t);
            const glm::mat4& P = light->getShadowProjectionMatrix(t);
            const glm::mat4& V = light->getShadowViewMatrix(t);

            vera::Shader* shadowShader = m_floor.getBufferShader("shadow");
            if (m_floor.getVbo() && shadowShader != nullptr) {
                TRACK_BEGIN("render:scene:shadowmap:floor")
                const glm::mat4 M = originM * m_floor.getTransformMatrix();
                shadowShader->use();
                _uniforms.feedTo( shadowShader, false );
                shadowShader->setUniform( "u_modelViewProjectionMatrix", P * V * M );
                shadowShader->setUniform( "u_projectionMatrix", P );
                shadowShader->setUniform( "u_viewMatrix", V );
                shadowShader->setUniform( "u_modelMatrix", M );
                shadowShader->setUniform( "u_model", m_origin.getPosition() + m_floor.getPosition() );
                m_floor.render(shadowShader);
                TRACK_END("render:scene:shadowmap:floor")
            }

            for (vera::ModelsMap::iterator mit = _uniforms.models.begin(); mit != _uniforms.models.end(); ++mit) {
                if (!isModelVisible(mit->second))
                    continue;

                shadowShader = mit->second->getBufferShader("shadow");
                if (shadowShader == nullptr)
                    continue;

                TRACK_BEGIN("render:scene:shadowmap:" + mit->second->getName())
                const glm::mat4 M = originM * mit->second->getTransformMatrix();
                shadowShader->use();
                _uniforms.feedTo( shadowShader, false );
                shadowShader->setUniform( "u_modelViewProjectionMatrix", P * V * M );
                shadowShader->setUniform( "u_projectionMatrix", P );
                shadowShader->setUniform( "u_viewMatrix", V );
                shadowShader->setUniform( "u_modelMatrix", M );
                shadowShader->setUniform( "u_model", m_origin.getPosition() + mit->second->getPosition() );
                mit->second->render(shadowShader);
                TRACK_END("render:scene:shadowmap:" + mit->second->getName())
            }
        }
        light->unbindShadowMap();
    }
    TRACK_END("render:scene:shadowmap")
}

void SceneRender::renderBackground(Uniforms& _uniforms) {
    if (m_background) {
        TRACK_BEGIN("render:scene:background")
        vera::setDepthTest(false);

        m_background_shader.use();
        m_background_shader.setUniform("u_modelMatrix", glm::mat4(1.0));
        m_background_shader.setUniform("u_viewMatrix", glm::mat4(1.0));
        m_background_shader.setUniform("u_projectionMatrix", glm::mat4(1.0));
        m_background_shader.setUniform("u_modelViewProjectionMatrix", glm::mat4(1.0));

        // Update Uniforms and textures
        _uniforms.feedTo( &m_background_shader );

        vera::billboard()->render( &m_background_shader );

        TRACK_END("render:scene:background")
    }

    else if (_uniforms.activeCubemap) {
        if (showCubebox && _uniforms.activeCubemap->loaded()) {
            TRACK_BEGIN("render:scene:cubemap")

            vera::setDepthTest(false);

            if (!m_cubemap_vbo)
                m_cubemap_vbo = std::unique_ptr<vera::Vbo>(new vera::Vbo( vera::cubeMesh(1.0f) ));

            glm::mat4 ori = glm::inverse(_uniforms.activeCamera->getOrientationMatrix());

            #if defined(__EMSCRIPTEN__)
            if (vera::getXR() == vera::VR_MODE)
                ori = glm::inverse(ori);
            #endif

            m_cubemap_shader.use();
            m_cubemap_shader.setUniform("u_modelViewProjectionMatrix", _uniforms.activeCamera->getProjectionMatrix() * ori);
            m_cubemap_shader.setUniform("u_modelMatrix", glm::mat4(1.0));
            m_cubemap_shader.setUniform("u_viewMatrix", ori);
            m_cubemap_shader.setUniform("u_projectionMatrix", _uniforms.activeCamera->getProjectionMatrix());
            m_cubemap_shader.setUniformTextureCube("u_cubeMap", _uniforms.activeCubemap, 0);
            m_cubemap_vbo->render(&m_cubemap_shader);

            TRACK_END("render:scene:cubemap")
        }
    }
}

void SceneRender::renderFloor(Uniforms& _uniforms) {
    if (m_floor_subd_target >= 0) {
        //  Floor
        if (m_floor_subd_target != m_floor_subd) {
            m_floor.setGeom( vera::floorMesh(m_area * 10.0f, m_floor_subd_target, m_floor_height) );
            m_floor_subd = m_floor_subd_target;
            m_floor.addDefine("FLOOR_SUBD", vera::toString(m_floor_subd) );
            m_floor.addDefine("FLOOR_AREA", vera::toString(m_area * 10.0f) );
            m_floor.addDefine("FLOOR_HEIGHT", vera::toString(m_floor_height) );
        }

        if (m_floor.getVbo()) {
            m_floor.getShader()->use();

            _uniforms.feedTo( m_floor.getShader(), true, true );

            m_floor.getShader()->setUniform("u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() * m_floor.getTransformMatrix() );
            m_floor.getShader()->setUniform("u_modelMatrix", m_origin.getTransformMatrix() * m_floor.getTransformMatrix() );
            m_floor.getShader()->setUniform("u_model", m_origin.getPosition() + m_floor.getPosition() );

            for (size_t i = 0; i < buffersFbo.size(); i++)
                m_floor.getShader()->setUniformTexture("u_sceneBuffer" + vera::toString(i), buffersFbo[i], m_floor.getShader()->textureIndex++);


            m_floor.render();
        }
    }
}

void SceneRender::renderDevLook(Uniforms& _uniforms) {
    for (size_t i = 0; i < m_devlook_spheres.size(); i++) {
        if (m_devlook_spheres[i]->getVbo() == nullptr)
            continue;

        m_devlook_spheres[i]->getShader()->use();
        _uniforms.feedTo( m_devlook_spheres[i]->getShader() );
        m_devlook_spheres[i]->render();
    }

    for (size_t i = 0; i < m_devlook_billboards.size(); i++) {
        if (m_devlook_billboards[i]->getVbo() == nullptr)
            continue;

        m_devlook_billboards[i]->getShader()->use();
        _uniforms.feedTo( m_devlook_billboards[i]->getShader() );
        m_devlook_billboards[i]->render();
    }
}

void SceneRender::renderDebug(Uniforms& _uniforms) {
    vera::setDepthTest(true);
    vera::blendMode(vera::BLEND_ALPHA);

    vera::Shader* fill = vera::fillShader();
    
    // Draw Bounding boxes
    if (showBBoxes) {
        vera::strokeWeight(2.0f);
        vera::stroke(glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
        for (vera::ModelsMap::iterator it = _uniforms.models.begin(); it != _uniforms.models.end(); ++it) {
            if (!isModelVisible(it->second))
                continue;

            vera::applyMatrix( it->second->getTransformMatrix() );
            vera::model( it->second->getVboBbox() );

            if (it->second->getGsplat() != nullptr) {
                it->second->getGsplat()->renderBlocks(_uniforms.activeCamera, it->second->getTransformMatrix());
            }
        }

        vera::resetMatrix();
        vera::fill(.8f);
        vera::textSize(24.0f);
        vera::labels();
    }

    // Shared with the camera gizmos below, so the orbit pivot's axis marker
    // is visually tied to the cameras that orbit around it.
    const glm::vec4 cameraGizmoColor(1.0f, 0.8f, 0.2f, 1.0f);

    // Cameras (e.g. multiple poses loaded from a camera.csv file), shown
    // alongside axis/grid/bboxes since they're all spatial-reference debug aids.
    // The active camera is skipped since we're currently looking through it.
    if (showAxis || showGrid || showBBoxes) {
        vera::strokeWeight(2.0f);
        vera::stroke(cameraGizmoColor);
        // Scale the gizmo to the scene's own bounding radius (m_area) rather
        // than a fixed size, so it stays legible whether the loaded scene is
        // unit-scale or a raw photogrammetry/COLMAP scan spanning tens of units.
        float gizmoSize = m_area * 0.05f;
        for (vera::CamerasMap::iterator it = _uniforms.cameras.begin(); it != _uniforms.cameras.end(); ++it) {
            if (it->second == _uniforms.activeCamera)
                continue;

            vera::drawCamera(it->second, gizmoSize);
        }
    }

    // Axis
    if (showAxis) {
        if (m_axis_vbo == nullptr)
            m_axis_vbo = std::unique_ptr<vera::Vbo>(new vera::Vbo( vera::axisMesh(_uniforms.activeCamera->getFarClip(), m_floor_height) ));

        // World origin (0,0,0)
        vera::strokeWeight(2.0f);
        vera::stroke( glm::vec4(1.0f) );
        vera::model( m_axis_vbo.get() );

        // Camera orbit pivot -- same color as the camera gizmos, since this
        // is the point they all orbit around.
        if (_uniforms.activeCamera ) {;
            vera::push();
            vera::translate( _uniforms.activeCamera->getTarget() );
            vera::stroke( cameraGizmoColor );
            vera::strokeWeight(2.0f);
            vera::model( m_axis_vbo.get() );
            vera::pop();
        }
    }
    
    // Grid
    if (showGrid) {
        if (m_grid_vbo == nullptr)
            m_grid_vbo = std::unique_ptr<vera::Vbo>(new vera::Vbo( vera::gridMesh(_uniforms.activeCamera->getFarClip(), _uniforms.activeCamera->getFarClip() / 20.0, m_floor_height) ));

        vera::strokeWeight(1.0f);
        vera::stroke( glm::vec4(0.5f) );
        vera::model( m_grid_vbo.get() );
    }

    // Light
    if (vera::getWindowStyle() != vera::EMBEDDED)
    {
        if (m_lightUI_vbo == nullptr)
            m_lightUI_vbo = std::unique_ptr<vera::Vbo>(new vera::Vbo( vera::rectMesh(0.0,0.0,0.0,0.0) ));

        m_lightUI_shader.use();
        m_lightUI_shader.setUniform("u_scale", 2.0f, 2.0f);
        m_lightUI_shader.setUniform("u_viewMatrix", _uniforms.activeCamera->getViewMatrix());
        m_lightUI_shader.setUniform("u_modelViewProjectionMatrix", vera::projectionViewWorldMatrix() );

        for (vera::LightsMap::iterator it = _uniforms.lights.begin(); it != _uniforms.lights.end(); ++it) {
            m_lightUI_shader.setUniform("u_translate", it->second->getPosition());
            m_lightUI_shader.setUniform("u_color", glm::vec4(it->second->color, 1.0));
            m_lightUI_vbo->render( &m_lightUI_shader );
        }
    }

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    vera::setDepthTest(false);
}
