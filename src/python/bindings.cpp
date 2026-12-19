#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <string>
#include <vector>

#include "engine.h"
#include "headless.h"
#include "vera/types/node.h"
#include "vera/types/mesh.h"
#include "vera/types/light.h"
#include "vera/types/camera.h"
#include "vera/types/model.h"

namespace py = pybind11;

#define GET(type, name) \
    #name,\
    [](const type& obj) { return obj.name; }

#define GETSET(type, name) \
    #name,\
    [](const type& obj) { return obj.name; },\
    [](type& obj, const auto& value) { obj.name = value; }

PYBIND11_MODULE(PyGlslViewer, m) {
    m.doc() = "PyGlslViewer bindings";
    
    /**
     * Integration classes
     */

    py::class_<vera::Node>(m, "Node")
        .def(py::init<>())
        .def("setScale",py::overload_cast<float>(&vera::Node::setScale), py::arg("s"))
        .def("setScale",py::overload_cast<float,float,float>(&vera::Node::setScale), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setPosition",py::overload_cast<float,float,float>(&vera::Node::setPosition), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float>(&vera::Node::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float,float>(&vera::Node::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("setOrientation",py::overload_cast<float,float,float, float,float,float, float,float,float>(&vera::Node::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("x3"), py::arg("y3"), py::arg("z3") )
        .def("setOrientation",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Node::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("setTransformMatrix",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Node::setTransformMatrix), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )

        .def("getPitch",&vera::Node::getPitch)
        .def("getHeading",&vera::Node::getHeading)
        .def("getRoll",&vera::Node::getRoll)

        .def("scale",py::overload_cast<float>(&vera::Node::scale), py::arg("s"))
        .def("scale",py::overload_cast<float,float,float>(&vera::Node::scale), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("truck",&vera::Node::truck, py::arg("_amount"))
        .def("boom",&vera::Node::boom, py::arg("_amount"))
        .def("dolly",&vera::Node::dolly, py::arg("_amount"))
        .def("translate",py::overload_cast<float,float,float>(&vera::Node::translate), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("rotate",py::overload_cast<float,float,float,float>(&vera::Node::rotate), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("apply",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Node::apply), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("reset",&vera::Node::reset)
    ;

    py::class_<vera::Camera>(m, "Camera")
        .def(py::init<>())
        .def("setScale",py::overload_cast<float>(&vera::Camera::setScale), py::arg("s"))
        .def("setScale",py::overload_cast<float,float,float>(&vera::Camera::setScale), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setPosition",py::overload_cast<float,float,float>(&vera::Camera::setPosition), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float>(&vera::Camera::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float,float>(&vera::Camera::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("setOrientation",py::overload_cast<float,float,float, float,float,float, float,float,float>(&vera::Camera::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("x3"), py::arg("y3"), py::arg("z3") )
        .def("setOrientation",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Camera::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("setTransformMatrix",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Camera::setTransformMatrix), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("setProjection",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Camera::setProjection), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("setFOV",&vera::Camera::setFOV, py::arg("_fov"), "Vertical field of view in radians.")
        .def("getFOV",&vera::Camera::getFOV, "Vertical field of view in radians.")
        .def("setAspect",&vera::Camera::setAspect, py::arg("_aspect"))
        .def("setViewport",&vera::Camera::setViewport, py::arg("_width"), py::arg("_height"))
        .def("setClipping",&vera::Camera::setClipping, py::arg("_near_clip_distance"), py::arg("_far_clip_distance"))
        .def("setDistance",&vera::Camera::setDistance, py::arg("_distance"))
        .def("setVirtualOffset",&vera::Camera::setVirtualOffset, py::arg("_scale"), py::arg("_currentViewIndex"), py::arg("_totalViews"), py::arg("aspect"))
        .def("setExposure",&vera::Camera::setExposure, py::arg("_aperture"), py::arg("_shutterSpeed"), py::arg("_sensitivity"))
        .def("setTarget",py::overload_cast<float,float,float>(&vera::Camera::setTarget), py::arg("x"), py::arg("y"), py::arg("z"))

        .def("getPitch",&vera::Camera::getPitch)
        .def("getHeading",&vera::Camera::getHeading)
        .def("getRoll",&vera::Camera::getRoll)

        .def("scale",py::overload_cast<float>(&vera::Camera::scale), py::arg("s"))
        .def("scale",py::overload_cast<float,float,float>(&vera::Camera::scale), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("truck",&vera::Camera::truck, py::arg("_amount"))
        .def("boom",&vera::Camera::boom, py::arg("_amount"))
        .def("dolly",&vera::Camera::dolly, py::arg("_amount"))
        .def("translate",py::overload_cast<float,float,float>(&vera::Camera::translate), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("rotate",py::overload_cast<float,float,float,float>(&vera::Camera::rotate), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("apply",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Camera::apply), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("reset",&vera::Camera::reset)
    ;

    py::enum_<vera::DrawMode>(m, "DrawMode")
        .value("POINTS",        vera::POINTS)
        .value("LINES",         vera::LINES)
        .value("LINE_STRIP",    vera::LINE_STRIP)
        .value("LINE_LOOP",     vera::LINE_LOOP)
        .value("TRIANGLES",     vera::TRIANGLES)
        .value("TRIANGLE_STRIP", vera::TRIANGLE_STRIP)
        .value("TRIANGLE_FAN",  vera::TRIANGLE_FAN)
        .export_values();
    ;

    py::class_<vera::Mesh>(m, "Mesh")
        .def(py::init<>())
        .def("setDrawMode", py::overload_cast<vera::DrawMode>(&vera::Mesh::setDrawMode), py::arg("_drawMode"))
        .def("addVertex",py::overload_cast<float,float,float>(&vera::Mesh::addVertex), py::arg("_x"), py::arg("_y"), py::arg("_z"))
        .def("getVerticesTotal",&vera::Mesh::getVerticesTotal)
        .def("addColor",py::overload_cast<float,float,float,float>(&vera::Mesh::addColor), py::arg("_r"), py::arg("_g"), py::arg("_b"), py::arg("_a"))
        .def("addNormal",py::overload_cast<float,float,float>(&vera::Mesh::addNormal), py::arg("_x"), py::arg("_y"), py::arg("_z"))
        .def("computeNormals",&vera::Mesh::computeNormals)
        .def("smoothNormals",&vera::Mesh::smoothNormals, py::arg("_angle"))
        .def("invertNormals",&vera::Mesh::invertNormals)
        .def("flatNormals",&vera::Mesh::flatNormals)
        .def("computeTangents",&vera::Mesh::computeTangents)
        .def("addTexCoord",py::overload_cast<float,float>(&vera::Mesh::addTexCoord), py::arg("_u"), py::arg("_v"))
        .def("addIndex",&vera::Mesh::addIndex, py::arg("_i"))
        .def("addTriangleIndices", &vera::Mesh::addTriangleIndices, py::arg("index1"), py::arg("index2"), py::arg("index3"))
        .def("invertWindingOrder",&vera::Mesh::invertWindingOrder)
    ;

    py::class_<vera::Model>(m, "Model")
        .def(py::init<>())
        .def("setScale",py::overload_cast<float>(&vera::Model::setScale), py::arg("s"))
        .def("setScale",py::overload_cast<float,float,float>(&vera::Model::setScale), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setPosition",py::overload_cast<float,float,float>(&vera::Model::setPosition), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float>(&vera::Model::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float,float>(&vera::Model::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("setOrientation",py::overload_cast<float,float,float, float,float,float, float,float,float>(&vera::Model::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("x3"), py::arg("y3"), py::arg("z3") )
        .def("setOrientation",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Model::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("setTransformMatrix",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Model::setTransformMatrix), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )

        .def("getPitch",&vera::Model::getPitch)
        .def("getHeading",&vera::Model::getHeading)
        .def("getRoll",&vera::Model::getRoll)

        .def("scale",py::overload_cast<float>(&vera::Model::scale), py::arg("s"))
        .def("scale",py::overload_cast<float,float,float>(&vera::Model::scale), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("truck",&vera::Model::truck, py::arg("_amount"))
        .def("boom",&vera::Model::boom, py::arg("_amount"))
        .def("dolly",&vera::Model::dolly, py::arg("_amount"))
        .def("translate",py::overload_cast<float,float,float>(&vera::Model::translate), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("rotate",py::overload_cast<float,float,float,float>(&vera::Model::rotate), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("apply",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Model::apply), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("reset",&vera::Model::reset)

        .def("loaded",&vera::Model::loaded)
        .def("addDefine",&vera::Model::addDefine, py::arg("_define"), py::arg("_value"))
        .def("delDefine",&vera::Model::delDefine, py::arg("_define"))
        .def("clear",&vera::Model::clear)
        .def("setGeom",&vera::Model::setGeom, py::arg("_mesh"))
        .def("setName",&vera::Model::setName, py::arg("_str"))
        .def("setShader",&vera::Model::setShader, py::arg("_fragStr"), py::arg("_vertStr"))
        .def("setBufferShader",&vera::Model::setBufferShader, py::arg("_bufferName"), py::arg("_fragStr"), py::arg("_vertStr"))
        .def("getName",&vera::Model::getName)
        .def("getArea",&vera::Model::getArea)
        .def("printDefines",&vera::Model::printDefines)
        .def("printVboInfo",&vera::Model::printVboInfo)
        .def_readwrite("mesh", &vera::Model::mesh);
    ;

    py::enum_<vera::LightType>(m, "LightType")
        .value("LIGHT_DIRECTIONAL", vera::LIGHT_DIRECTIONAL)
        .value("LIGHT_POINT",       vera::LIGHT_POINT)
        .value("LIGHT_SPOT",        vera::LIGHT_SPOT)
        .export_values();
    ;

    py::class_<vera::Light>(m, "Light")
    .def(py::init<>())
        .def("setPosition",py::overload_cast<float,float,float>(&vera::Light::setPosition), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float>(&vera::Light::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("setOrientation",py::overload_cast<float,float,float,float>(&vera::Light::setOrientation), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("setOrientation",py::overload_cast<float,float,float, float,float,float, float,float,float>(&vera::Light::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("x3"), py::arg("y3"), py::arg("z3") )
        .def("setOrientation",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Light::setOrientation), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )

        .def("getPitch",&vera::Light::getPitch)
        .def("getHeading",&vera::Light::getHeading)
        .def("getRoll",&vera::Light::getRoll)

        .def("truck",&vera::Light::truck, py::arg("_amount"))
        .def("boom",&vera::Light::boom, py::arg("_amount"))
        .def("dolly",&vera::Light::dolly, py::arg("_amount"))
        .def("translate",py::overload_cast<float,float,float>(&vera::Light::translate), py::arg("x"), py::arg("y"), py::arg("z"))
        .def("rotate",py::overload_cast<float,float,float,float>(&vera::Light::rotate), py::arg("x"), py::arg("y"), py::arg("z"), py::arg("w"))
        .def("apply",py::overload_cast<float,float,float,float, float,float,float,float, float,float,float,float, float,float,float,float>(&vera::Light::apply), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        .def("reset",&vera::Light::reset)

        .def("setType", &vera::Light::setType, py::arg("_type"))
        .def("setColor",&vera::Light::setColor, py::arg("_r"), py::arg("_g"), py::arg("_b"))
        .def("setDirection",py::overload_cast<float,float,float>(&vera::Light::setDirection), py::arg("_x"), py::arg("_y"), py::arg("_z"))
        .def("setIntensity",&vera::Light::setIntensity, py::arg("_intensity"))
        .def("setFallOff",&vera::Light::setFallOff, py::arg("_falloff"))
        .def("setSpotAngle",&vera::Light::setSpotAngle, py::arg("_angle"), py::arg("_blend") = 0.15f)
    ;

    py::enum_<ShaderType>(m, "ShaderType")
        .value("FRAGMENT",  FRAGMENT)
        .value("VERTEX",    VERTEX)
        .export_values();
    ;

    py::class_<Uniforms>(m, "Uniforms")
        .def(py::init<>())

        .def("load",&Uniforms::load, py::arg("_name"), py::arg("_verbose"))
        .def("update", &Uniforms::update)

        .def("addTexture", py::overload_cast<const std::string&,const std::string&,bool,bool>(&Uniforms::addTexture), py::arg("_name"), py::arg("_path"), py::arg("_flip"), py::arg("_verbose"))
        // .def("addTexture", py::overload_cast<std::string,vera::Image,bool,bool>(&Uniforms::addTexture), py::arg("_name"), py::arg("_path"), py::arg("_flip"), py::arg("_verbose"))
        .def("addBumpTexture", &Uniforms::addBumpTexture, py::arg("_name"), py::arg("_path"), py::arg("_flip"), py::arg("_verbose"))
        .def("printTextures", &Uniforms::printTextures)
        .def("clearTextures", &Uniforms::clearTextures)

        .def("addCubemap", &Uniforms::addCubemap, py::arg("_name"), py::arg("_filename"), py::arg("_verbose"))
        .def("clearCubemaps", &Uniforms::clearCubemaps)
        .def("printCubemaps", &Uniforms::printCubemaps)


        .def("setSunPosition",py::overload_cast<float,float,float>(&Uniforms::setSunPosition), py::arg("_az"), py::arg("_elev"), py::arg("_distance"))
        .def("setSkyTurbidity", &Uniforms::setSkyTurbidity, py::arg("_turbidity"))
        // .def("setGroundAlbedo", &Uniforms::setGroundAlbedo, py::arg("_turbidity"))
        .def("getSunAzimuth", &Uniforms::getSunAzimuth)
        .def("getSunElevation", &Uniforms::getSunElevation)
        .def("getSkyTurbidity", &Uniforms::getSkyTurbidity)
        .def("getGroundAlbedo", &Uniforms::getGroundAlbedo)

        .def("clear", &Uniforms::clear)
        .def("flagChange", &Uniforms::flagChange)
        .def("resetChange", &Uniforms::resetChange)
        .def("haveChange", &Uniforms::haveChange)

        .def("addDefine",&Uniforms::addDefine, py::arg("_define"), py::arg("_value"))
        .def("delDefine",&Uniforms::delDefine, py::arg("_define"))
        .def("printDefines",&Uniforms::printDefines)

        .def("printBuffers",&Uniforms::printBuffers)
        .def("clearBuffers",&Uniforms::clearBuffers)

        .def("set",py::overload_cast<const std::string&,float>(&Uniforms::set), py::arg("_name"), py::arg("_value"))
        .def("set",py::overload_cast<const std::string&,float,float>(&Uniforms::set), py::arg("_name"), py::arg("_x"), py::arg("_y"))
        .def("set",py::overload_cast<const std::string&,float,float,float>(&Uniforms::set), py::arg("_name"), py::arg("_x"), py::arg("_y"), py::arg("_z"))
        .def("set",py::overload_cast<const std::string&,float,float,float,float>(&Uniforms::set), py::arg("_name"), py::arg("_x"), py::arg("_y"), py::arg("_z"), py::arg("_w"))
        .def("checkUniforms",&Uniforms::checkUniforms, py::arg("_vert_src"), py::arg("_frag_src"))
        .def("parseLine",&Uniforms::parseLine, py::arg("_line"))
        .def("clearUniforms",&Uniforms::clearUniforms)
        .def("printAvailableUniforms",&Uniforms::printAvailableUniforms, py::arg("_non_active"))
        .def("printDefinedUniforms",&Uniforms::printDefinedUniforms, py::arg("_csv"))

        .def("addCameraPath",&Uniforms::addCameraPath, py::arg("_name"))
    ;

    // py::enum_<vera::BlendMode>(m, "BlendMode")
    //     .value("BLEND_NONE",        vera::BLEND_NONE)
    //     .value("BLEND_ALPHA",       vera::BLEND_ALPHA)
    //     .value("BLEND_ADD",         vera::BLEND_ADD)
    //     .value("BLEND_MULTIPLY",    vera::BLEND_MULTIPLY)
    //     .value("BLEND_SCREEN",      vera::BLEND_SCREEN)
    //     .value("BLEND_SUBSTRACT",   vera::BLEND_SUBSTRACT)
    //     .export_values();
    // ;

    py::class_<Engine>(m, "Engine")
        .def(py::init<>())

        .def("loadMesh",&Engine::loadMesh, py::arg("_name"), py::arg("_mesh"))
        .def("loadImage",&Engine::loadImage, py::arg("_name"), py::arg("_path"), py::arg("_flip"))
        .def("loadShaders", &Engine::loadShaders)

        .def("setBlendMode", &Engine::setBlendMode, py::arg("_blend"))
        .def("getBlendMode", &Engine::getBlendMode)
        .def("setCamera", &Engine::setCamera, py::arg("_cam"))
        .def("setSun", &Engine::setSun, py::arg("_light"))
        .def("setSource",&Engine::setSource, py::arg("_type"), py::arg("_source"))
        .def("setFrame",&Engine::setFrame, py::arg("_frame"))
        .def("setMeshTransformMatrix",&Engine::setMeshTransformMatrix, py::arg("_name"), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        
        .def("setOutput", &Engine::setOutput, py::arg("_path"))
        .def("setFps", &Engine::setFps, py::arg("setFps"))
        .def("setUniform", &Engine::setUniform, py::arg("_name"), py::arg("_values"))

        .def("getSource",&Engine::getSource, py::arg("_type"))
        .def("getOutputFboId",&Engine::getOutputFboId)

        .def("printDefines", &Engine::printDefines)
        .def("printLights", &Engine::printLights)
        .def("printMaterials", &Engine::printMaterials)
        .def("printShaders", &Engine::printShaders)

        .def("clearModels", &Engine::clearModels)
        .def("printModels", &Engine::printModels)

        .def("showTextures",&Engine::showTextures, py::arg("_value"))
        .def("haveTexture",&Engine::haveTexture, py::arg("_name"))
        .def("loadTexture",&Engine::loadTexture, py::arg("_name"), py::arg("_width"), py::arg("_height"), py::arg("_channels"), py::arg("_pixels"))
        .def("addTexture",&Engine::addTexture, py::arg("_name"), py::arg("_width"), py::arg("_height"), py::arg("_id"))
        .def("printTextures", &Engine::printTextures)

        .def("setSkyTurbidity", &Engine::setSkyTurbidity, py::arg("_turbidity"))
        .def("setSkyGround", &Engine::setSkyGround, py::arg("_r"), py::arg("_g"), py::arg("_b"))

        .def("showCubemap",&Engine::showCubemap, py::arg("_value"))
        .def("enableCubemap",&Engine::enableCubemap, py::arg("_value"))
        .def("haveCubemap",&Engine::haveCubemap, py::arg("_name"))
        .def("addCubemap",&Engine::addCubemap, py::arg("_name"), py::arg("_width"), py::arg("_height"), py::arg("_channels"), py::arg("_pixels"))
        .def("printCubemaps", &Engine::printCubemaps)

        .def("showPasses",&Engine::showPasses, py::arg("_value"))
        .def("printBuffers", &Engine::printBuffers)

        .def("showHistogram",&Engine::showHistogram, py::arg("_value"))
        .def("showBoudningBox",&Engine::showBoudningBox, py::arg("_value"))
        .def("setFxaa",&Engine::setFxaa, py::arg("_value"))

        .def("init", &Engine::init)
        .def("resize",&Engine::resize, py::arg("width"), py::arg("height"))
        .def("draw", &Engine::draw)
        
        .def_readwrite("include_folders", &Engine::include_folders)
        .def_readwrite("screenshotFile", &Engine::screenshotFile)

        .def_readwrite("frag_index", &Engine::frag_index)
        .def_readwrite("vert_index", &Engine::vert_index)
        .def_readwrite("geom_index", &Engine::geom_index)
        .def_readwrite("help", &Engine::help)
        .def_readwrite("fxaa", &Engine::fxaa)
    ;

    py::class_<Headless>(m, "Headless")
        .def(py::init<>())

        .def("loadMesh",&Headless::loadMesh, py::arg("_name"), py::arg("_mesh"))
        .def("loadImage",&Headless::loadImage, py::arg("_name"), py::arg("_path"), py::arg("_flip"))
        .def("loadShaders", &Headless::loadShaders)

        .def("setCamera", &Headless::setCamera, py::arg("_cam"))
        .def("setSun", &Headless::setSun, py::arg("_light"))
        .def("setSource",&Headless::setSource, py::arg("_type"), py::arg("_source"))
        .def("setFrame",&Headless::setFrame, py::arg("_frame"))
        .def("setMeshTransformMatrix",&Headless::setMeshTransformMatrix, py::arg("_name"), py::arg("x1"), py::arg("y1"), py::arg("z1"), py::arg("w1"), py::arg("x2"), py::arg("y2"), py::arg("z2"), py::arg("w2"), py::arg("x3"), py::arg("y3"), py::arg("z3"), py::arg("w3"), py::arg("x4"), py::arg("y4"), py::arg("z4"), py::arg("w4") )
        
        .def("setOutput", &Headless::setOutput, py::arg("_path"))
        .def("setFps", &Headless::setFps, py::arg("setFps"))
        .def("setUniform", &Engine::setUniform, py::arg("_name"), py::arg("_values"))

        .def("getSource",&Headless::getSource, py::arg("_type"))
        .def("getOutputFboId",&Headless::getOutputFboId)

        .def("printDefines", &Headless::printDefines)
        .def("printLights", &Headless::printLights)
        .def("printMaterials", &Headless::printMaterials)
        .def("printShaders", &Headless::printShaders)

        .def("clearModels", &Headless::clearModels)
        .def("printModels", &Headless::printModels)

        .def("showTextures",&Headless::showTextures, py::arg("_value"))
        .def("haveTexture",&Headless::haveTexture, py::arg("_name"))
        .def("loadTexture",&Headless::loadTexture, py::arg("_name"), py::arg("_width"), py::arg("_height"), py::arg("_channels"), py::arg("_pixels"))
        .def("addTexture",&Engine::addTexture, py::arg("_name"), py::arg("_width"), py::arg("_height"), py::arg("_id"))
        .def("printTextures", &Headless::printTextures)

        .def("setSkyTurbidity", &Headless::setSkyTurbidity, py::arg("_turbidity"))
        .def("setSkyGround", &Headless::setSkyGround, py::arg("_r"), py::arg("_g"), py::arg("_b"))

        .def("showCubemap",&Headless::showCubemap, py::arg("_value"))
        .def("enableCubemap",&Headless::enableCubemap, py::arg("_value"))
        .def("haveCubemap",&Headless::haveCubemap, py::arg("_name"))
        .def("addCubemap",&Headless::addCubemap, py::arg("_name"), py::arg("_width"), py::arg("_height"), py::arg("_channels"), py::arg("_pixels"))
        .def("printCubemaps", &Headless::printCubemaps)

        .def("showPasses",&Headless::showPasses, py::arg("_value"))
        .def("printBuffers", &Headless::printBuffers)

        .def("showHistogram",&Headless::showHistogram, py::arg("_value"))
        .def("showBoudningBox",&Headless::showBoudningBox, py::arg("_value"))
        .def("setFxaa",&Headless::setFxaa, py::arg("_value"))

        .def("init", &Headless::init)
        .def("resize",&Headless::resize, py::arg("width"), py::arg("height"))
        .def("draw", &Headless::draw)
        .def("close", &Headless::close)
        
        .def_readwrite("include_folders", &Headless::include_folders)
        .def_readwrite("screenshotFile", &Headless::screenshotFile)

        .def_readwrite("frag_index", &Headless::frag_index)
        .def_readwrite("vert_index", &Headless::vert_index)
        .def_readwrite("geom_index", &Headless::geom_index)
        .def_readwrite("help", &Headless::help)
        .def_readwrite("fxaa", &Headless::fxaa)
    ;
}
