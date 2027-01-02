#if defined(__EMSCRIPTEN__)
#define GLFW_INCLUDE_ES3
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif

#include <sys/stat.h>

#ifndef PLATFORM_WINDOWS
#include <unistd.h>
#include <stdlib.h>
#endif

#include <map>
#include <thread>
#include <mutex>
#include <atomic>
#include <iostream>
#include <fstream>
#include <sstream>

#include "vera/window.h"
#include "vera/gl/gl.h"
#include "vera/ops/fs.h"
#include "vera/ops/draw.h"
#include "vera/ops/math.h"
#include "vera/ops/time.h"
#include "vera/ops/pixel.h"
#include "vera/ops/string.h"
#include "vera/ops/meshes.h"
#include "vera/shaders/defaultShaders.h"
#include "vera/xr/holoPlay.h"
#include "vera/xr/xr.h"

#include "core/glslViewer.h"
#include "core/tools/files.h"
#include "core/tools/text.h"
#include "core/tools/record.h"
#include "core/tools/console.h"
#include "core/tools/frameStats.h"
#if !defined(__EMSCRIPTEN__)
#include "vera/ui/mcpServer.h"
#include "vera/ui/mcpBroker.h"
#endif

#if defined(SUPPORT_NCURSES)
#include <ncurses.h>
#include <signal.h>
#endif

#if defined(DEBUG)
#define TRACK_BEGIN(A)      if (sandbox.uniforms.tracker.isRunning()) sandbox.uniforms.tracker.begin(A); 
#define TRACK_END(A)        if (sandbox.uniforms.tracker.isRunning()) sandbox.uniforms.tracker.end(A); 
#else 
#define TRACK_BEGIN(A)
#define TRACK_END(A)
#endif

// Global state variables/functions
std::string                 version = vera::toString(GLSLVIEWER_VERSION_MAJOR) + "." + vera::toString(GLSLVIEWER_VERSION_MINOR) + "." + vera::toString(GLSLVIEWER_VERSION_PATCH);
std::string                 about   = "GlslViewer " + version + " by Patricio Gonzalez Vivo ( http://patriciogonzalezvivo.com )"; 
std::string                 icon_base64 = "iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAYAAACqaXHeAAACzklEQVR4XmMYBaMhMBoCoyEwkkOAkV6e/w8EpNjFCAT0cBtNA4BUT+PyMC0Dg+oBQC1P0yswqBYAxHic2JikplmEshFVAgCfgylNvrQ0GxQ4FAUALsfRKs/Swj6yA4DenoclZWrbS1YAYHMEvaotfAFBjhtIDoDB4HlqBgJJAUBtz8PMoyT1UOomogOAVp6HxeZABQITuc1NajsYV+FGjPsocQtRKQDdcdT2PLInqWk2MWYRDABaeh7mQHrYgSslMTHQCeDzJHpMUZIdSPUO3hRArZgh1hx62wcKLKJTALl5kxRPUSslkOJWmmYBcmKU3tkBZwBQmg8pSc7UDgR8fmGidT0LM5+UAKU08EF2EpsNaJYFsDmAGI9hU0NJ24BQBGMNAGrEAK5YwGc2LT2Py16CKYDS0Cc2JdDC88S4nSpZgFCKIRQI5HieWqmU4gCAOYTcQKDE89QIBIoCAN0B5AQCeiFFKNmSaidZhSAxVSMuz1ISCKR6npwqFt1vNKkGyQkEcj3PQCGg2YAIKYFAqecpqakoSgHUcPhAep6k3iCulEbLpEuNQpVmhSCywbQIBHp4nqgUQMghsICgZiBQy/PEuB1rGUBuoUKNQKBVzONyG9WrQUoCgV7JHjn7MlHS6KFmwUhtzxObdZnI9QShgCMlJdA65vG5hSYtQVIKxoFI9iRnAZAGYpMUesqgpJVGrl5S3Eq3mSFSA5BanidkDk2zACmNJXLVMlAIRidHiQ1A9CRMSd7GlR2oaSaxZpGdBcgtFEEBjs1xtAhQYiJ3dIkMqWUItpinJPYoKcOo4RZGchwwGAKBWm5gJDcGaFGQEeMWatvLSO0kiKuQY6ACoEWgM9LSYdQIDHy1DTXKHqoEAMijxFSLxDqYmmYRimCqBQDMImIcT0mqo3aNQ/UAQPYctQKDltUsTQOAksAYqLYFwygYDYHREBgNgZEUAgDEsgRgHB+UVwAAAABJRU5ErkJggg==";
std::atomic<bool>           bKeepRunnig(true);
int                         textureCounter  = 0;        // number of textures to load
bool                        vFlip           = true;     // texture flip state 
bool                        bScreensaverMode = false;
bool                        bRunAtFullFps = false;
FrameStats                  frameStats;
std::atomic<int>            pendingWindowWidth(0);      // window size asked from other threads, applied by the main loop
std::atomic<int>            pendingWindowHeight(0);
bool                        bTerminate = false;
bool                        bStreamsPlaying = true;

#if !defined(__EMSCRIPTEN__)
void                        printUsage(char * executableName);
void                        onExit();

// MCP (Model Context Protocol) server over stdin/stdout, enabled with --mcp
bool                        mcpMode = false;
bool                        mcpListen = false;
std::string                 mcpId = "";
void                        mcpInit();
#endif

// The sandbox holds:
//  - the main shader (in 2D)
//  - the scene (when 3D geometry or vertex shaders are loaded)
//  - uniforms (all data pass to the shaders)
GlslViewer                  sandbox;

//  List of FILES to watch (code, images/video or geometry). 
// This will be use by the sandbox to hot reload or keep track of assets
WatchFileList               files;
std::mutex                  filesMutex;
#if !defined(__EMSCRIPTEN__)
void                        fileWatcherThread();
#endif


// Console COMMAND interface. A way to change the state of internal variables. 
// Note: the OSC listener reuse it to process events
CommandList                 commands;
std::mutex                  commandsMutex;
std::vector<std::string>    commandsArgs;    // Execute commands
bool                        commandsExit = false;
#if defined(SUPPORT_NCURSES)
bool                        commands_ncurses = true;
#else
bool                        commands_ncurses = false;
#endif
void                        commandsRun(const std::string &_cmd);
void                        commandsRun(const std::string &_cmd, std::mutex &_mutex);
vera::CommandResult         commandsExecute(const std::string &_cmd);
bool                        commandsFallback(const std::string &_cmd);
void                        commandsInit();

void loadFile(std::string path) {
    if ( vera::haveExt(path,"frag") || vera::haveExt(path,"fs")  ) {
        if (sandbox.frag_index == -1) {
            WatchFile file;
            file.type = FRAG_SHADER;
            file.path = path;
            file.lastChange = 0;
            files.push_back(file);
            sandbox.frag_index = files.size()-1;
        }
        else {
            files[sandbox.frag_index].path = path;
            files[sandbox.frag_index].lastChange = 0;
        }
    }
    // load vertex shader
    else if (   vera::haveExt(path,"vert") || vera::haveExt(path,"vs") ) {
        if (sandbox.vert_index == -1) {
            WatchFile file;
            file.type = VERT_SHADER;
            file.path = path;
            file.lastChange = 0;
            files.push_back(file);
            sandbox.vert_index = files.size()-1;
        }
        else {
            files[sandbox.vert_index].path = path;
            files[sandbox.vert_index].lastChange = 0;
        }
    }
    // load geometry
    else if (   vera::haveExt(path,"ply") || vera::haveExt(path,"PLY") ||
                vera::haveExt(path,"obj") || vera::haveExt(path,"OBJ") ||
                vera::haveExt(path,"stl") || vera::haveExt(path,"STL") ||
                vera::haveExt(path,"glb") || vera::haveExt(path,"GLB") ||
                vera::haveExt(path,"gltf") || vera::haveExt(path,"GLTF") ||
                vera::haveExt(path,"splat") || vera::haveExt(path,"SPLAT") ) {

        // If this exact file is already loaded just refresh it, otherwise add
        // it as an additional geometry (a mix of files can coexist).
        int existing = -1;
        for (size_t i = 0; i < sandbox.geom_indices.size(); i++)
            if (files[ sandbox.geom_indices[i] ].path == path) {
                existing = sandbox.geom_indices[i];
                break;
            }

        if (existing == -1) {
            WatchFile file;
            file.type = GEOMETRY;
            file.path = path;
            file.lastChange = 0;
            files.push_back(file);
            int idx = files.size()-1;
            sandbox.geom_indices.push_back(idx);
            if (sandbox.geom_index == -1)
                sandbox.geom_index = idx;
        }
        else
            files[existing].lastChange = 0;

        // Rebuild the scene from all geometry files (loadAssets re-loads each,
        // so clear the model map first to avoid stale/duplicate models).
        commandsRun("models,clear");
        sandbox.loadAssets(files);
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);


        commandsRun("update");
    }
    // load cubemap
    else if (   vera::haveExt(path,"hdr") || vera::haveExt(path,"HDR") ) {
        sandbox.uniforms.addCubemap("enviroment", path);
        sandbox.uniforms.activeCubemap = sandbox.uniforms.cubemaps["enviroment"];
        sandbox.getSceneRender().showCubebox = true;
        commandsRun("cubemap,on");
        commandsRun("update");
    }
    // load image 
    else if (   vera::haveExt(path,"png") || vera::haveExt(path,"PNG") ||
                vera::haveExt(path,"tga") || vera::haveExt(path,"TGA") ||
                vera::haveExt(path,"psd") || vera::haveExt(path,"PSD") ||
                vera::haveExt(path,"gif") || vera::haveExt(path,"GIF") ||
                vera::haveExt(path,"bmp") || vera::haveExt(path,"BMP") ||
                vera::haveExt(path,"jpg") || vera::haveExt(path,"JPG") ||
                vera::haveExt(path,"jpeg") || vera::haveExt(path,"JPEG")) {

        if ( sandbox.uniforms.addTexture("u_tex" + vera::toString(textureCounter), path, vFlip) )
            textureCounter++;

        commandsRun("update");
    }
    // load video file
    else if (   vera::haveExt(path,"mov") || vera::haveExt(path,"MOV") ||
                vera::haveExt(path,"mp4") || vera::haveExt(path,"MP4") ||
                vera::haveExt(path,"mkv") || vera::haveExt(path,"MKV") ||
                vera::haveExt(path,"mpg") || vera::haveExt(path,"MPG") ||
                vera::haveExt(path,"mpeg") || vera::haveExt(path,"MPEG") ||
                vera::haveExt(path,"h264") ) {
        if ( sandbox.uniforms.addStreamingTexture("u_tex" + vera::toString(textureCounter), path, vFlip, false) )
            textureCounter++;

        commandsRun("update");
    }
    // load CSVs
    else if (   vera::haveExt(path,"csv") || vera::haveExt(path, "CSV")) {
        std::string filename = vera::getFilename(path);
        filename = filename.substr(0, filename.find_last_of("."));

        // if filename starts with "u_" we will consider it a uniform sequence
        if (filename.find("u_") == 0) {
            if ( sandbox.uniforms.addSequence(filename, path) )
                std::cout << "Sequence " << filename << " added from " << path << std::endl;
        }
        // else, if filename starts with "camera..." we will consider it a camera sequence
        else if (filename.find("camera") == 0) {
            if ( sandbox.uniforms.addCameras(path) )
                std::cout << "Camera sequence added from " << path << std::endl;
        }
    }
}

#if !defined(__EMSCRIPTEN__)
// Console IN thread
void                        cinWatcherThread();
#else

// In WASM / EMSCRIPTEN projects there is nothreads, so instead of a Console IN rutine
// we expose a command function for the client, and commands are excecute in the main loop
extern "C"  {

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void command(char* c) {
    commandsArgs.push_back( std::string(c) );
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
char* query(char* c) {
    vera::CommandResult result = commandsExecute(std::string(c));

    static std::string lastResult;
    lastResult = result.output;
    if (!result.ok())
        lastResult += result.error;
    
    if (!lastResult.empty() && lastResult.back() == '\n') {
        lastResult.pop_back();
    }
    
    return (char*)lastResult.c_str();
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void setFrag(char* c) {
    sandbox.setSource(FRAGMENT, std::string(c) );
    sandbox.resetShaders(files);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void setVert(char* c) {
    sandbox.setSource(VERTEX, std::string(c) );
    sandbox.resetShaders(files);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
// Set fragment + vertex together, then compile ONCE. Calling setFrag() then
// setVert() (or vice versa) runs resetShaders() twice, and for a 3D scene the
// first of those adds LIGHT_SHADOWMAP (glslViewer.cpp) so the *second* compile
// sees the custom fragment referencing v_lightCoord while the just-swapped
// custom vertex hasn't been paired with it yet -> "FRAGMENT varying v_lightCoord
// does not match any VERTEX varying". The native CLI never hits this because it
// loads both sources and compiles once. This mirrors that single-compile path.
void setShaders(char* frag, char* vert) {
    sandbox.setSource(FRAGMENT, std::string(frag) );
    sandbox.setSource(VERTEX, std::string(vert) );
    sandbox.resetShaders(files);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void loadAsset(char* name, char* type) {
    loadFile(std::string(name));
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
// Load an image already written to MEMFS and bind it to a *named* sampler
// uniform (e.g. "u_alignedTex"), mirroring the native CLI's "-<name> <file>"
// branch (see the argument parser above). loadAsset() alone can't do this --
// it routes images through loadFile(), which only ever names them
// u_tex0/u_tex1/... by counter -- so a self-contained bundle whose shader
// samples named textures needs this explicit path.
void loadTexture(char* name, char* path) {
    sandbox.uniforms.addTexture(std::string(name), std::string(path), vFlip);
    commandsRun("update");
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
char* getFrag() {
    return (char*)sandbox.getSource(FRAGMENT).c_str();
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
char* getVert() {
    return (char*)sandbox.getSource(VERTEX).c_str();
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
char* getDefaultSceneFrag() {
    static std::string s = vera::getDefaultSrc(vera::FRAG_DEFAULT_SCENE);
    return (char*)s.c_str();      
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
char* getDefaultSceneVert() {
    static std::string s = vera::getDefaultSrc(vera::VERT_DEFAULT_SCENE);
    return (char*)s.c_str();
}

}
#endif

// Open Sound Control
#if defined(SUPPORT_OSC)
#include <lo/lo_cpp.h>
std::mutex                  oscMutex;
#endif
int                         oscPort = 0;
// MAIN LOOP
#if defined(__EMSCRIPTEN__)
EM_BOOL loop (double time, void* userData) {
#else
void loop() {
#endif
    // update time/delta/date and input events
    vera::updateGL();
    glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT );

    if (pendingWindowWidth.load() > 0 && pendingWindowHeight.load() > 0) {
        vera::setWindowSize(pendingWindowWidth.load(), pendingWindowHeight.load());
        pendingWindowWidth.store(0);
        pendingWindowHeight.store(0);
    }


    #ifdef __EMSCRIPTEN__
    // Excecute commands in the main loop in WASM/EMSCRIPTEN project because there is no multiple threads
    if (sandbox.isReady() && commandsArgs.size() > 0) {
        for (size_t i = 0; i < commandsArgs.size(); i++)
            commandsRun(commandsArgs[i]);
        commandsArgs.clear();
    }
    #else
    // If nothing in the scene change skip the frame and try to keep it at 60fps
    if (!bTerminate && !bRunAtFullFps && !sandbox.haveChange()) {
        std::this_thread::sleep_for(std::chrono::milliseconds( vera::getRestMs() ));
        return;
    }
    #endif

    // PREP for main render:
    //  - update uniforms
    //  - render buffers, double buffers and pyramid convolutions
    //  - render lighmaps (3D scenes only)
    //  - render normal/possition/extra g buffers (3D scenes only)
    //  - start the recording FBO (when recording)
    frameStats.begin();
    sandbox.renderPrep();

    // Render the main 2D Shader on a billboard or 3D Scene when there is geometry models
    // Note: if the render require multiple views of the render (for quilts or VR) it happens here.
    sandbox.render();

    // POST render:
    //  - post-processing render pass
    //  - close recording FBO (when recording)
    sandbox.renderPost();

    // UI render pass:
    //  - draw textures (debug)
    //  - draw render passes/buffers (debug)
    //  - draw plot widget (debug)
    //  - draw cursor
    //  - draw help prompt
    sandbox.renderUI();

    // Finish rendering triggering some events like
    //  - save image/frame if it's needed
    //  - anouncing the first pass have been made
    sandbox.renderDone();
    frameStats.end();

#ifndef __EMSCRIPTEN__
    if ( bTerminate && !sandbox.screenshotPending() )
        bKeepRunnig.store(false);
    else
#endif
    
    // Swap GL buffer
    TRACK_BEGIN("render:swap")
    vera::renderGL();
    TRACK_END("render:swap")

    #if defined(__EMSCRIPTEN__)
    return (vera::getXR() == vera::NONE_XR_MODE);
    #endif
}

// Main program
//============================================================================
int main(int argc, char **argv) {

    #if !defined(__EMSCRIPTEN__)
    // Broker mode: no window, just an MCP server (stdin/stdout) that launches and drives
    // glslViewer instances started with --mcp-listen
    for (int i = 1; i < argc; i++)
        if (std::string(argv[i]) == "--mcp-broker")
            return vera::runMcpBroker("glslViewer", version);
    #endif

    // FIRST parsing pass through arguments to understand what kind of 
    // WINDOW PROPERTIES and general enviroment set up needs to be created.
    vera::WindowProperties window_properties;

    bool displayHelp = false;
    bool haveVertexShader = false;
    bool haveFragmentShader = false;
    bool haveGeometry = false;
    bool haveTextures = false;

    for (int i = 1; i < argc ; i++) {
        std::string argument = std::string(argv[i]);
        if (        argument == "-x" ) {
            if (++i < argc)
                window_properties.screen_x = vera::toInt( std::string(argv[i]) );
            else
                std::cout << "Argument '" << argument << "' should be followed by a <pixels>. Skipping argument." << std::endl;
        }
        else if (   argument == "-y" ) {
            if(++i < argc)
                window_properties.screen_y = vera::toInt( std::string(argv[i]) );
            else
                std::cout << "Argument '" << argument << "' should be followed by a <pixels>. Skipping argument." << std::endl;
        }
        else if (   argument == "-s"    || argument == "-size"         || argument == "--size" ) {
            if(++i < argc) {
                window_properties.screen_width = vera::toInt( std::string(argv[i]) );
                window_properties.screen_height = vera::toInt( std::string(argv[i]) );
            }
            else
                std::cout << "Argument '" << argument << "' should be followed by a <pixels>. Skipping argument." << std::endl;
        }
        else if (   argument == "-w"    || argument == "-width"         || argument == "--width" ) {
            if(++i < argc)
                window_properties.screen_width = vera::toInt( std::string(argv[i]) );
            else
                std::cout << "Argument '" << argument << "' should be followed by a <pixels>. Skipping argument." << std::endl;
        }
        else if (   argument == "-h"    || argument == "-height"        || argument == "--height" ) {
            if(++i < argc)
                window_properties.screen_height = vera::toInt( std::string(argv[i]) );
            else
                std::cout << "Argument '" << argument << "' should be followed by a <pixels>. Skipping argument." << std::endl;
        }
        #if defined(DRIVER_GBM) 
        else if (   argument == "-d"    || argument == "-display"       || argument == "--display") {
            if (++i < argc)
                window_properties.display = std::string(argv[i]);
            else
                std::cout << "Argument '" << argument << "' should be followed by a the display address. Skipping argument." << std::endl;
        }
        #endif
        #if !defined(DRIVER_GLFW)
        else if (   argument == "-mouse"    || argument == "--mouse") {
            if (++i < argc)
                window_properties.mouse = std::string(argv[i]);
            else
                std::cout << "Argument '" << argument << "' should be followed by a the mouse address. Skipping argument." << std::endl;
        }
        #endif
        else if (   argument == "-help"     || argument == "--help" ) {
            displayHelp = true;
        }
        else if (   argument == "-v"        || argument == "-version"       || argument == "--version" ) {
            std::cout << version << std::endl;
        }
        else if (   argument == "-l"        || argument == "-life-coding"   || argument == "--life-coding" ){
            #if defined(DRIVER_BROADCOM) || defined(DRIVER_GBM) 
                window_properties.screen_x = window_properties.screen_width - 512;
                window_properties.screen_width = window_properties.screen_height = 512;
            #else
                if (window_properties.style == vera::UNDECORATED)
                    window_properties.style = vera::UNDECORATED_ALLWAYS_ON_TOP;
                else
                    window_properties.style = vera::ALLWAYS_ON_TOP;
            #endif
        }
        else if (   argument == "-undecorated"  ||  argument == "--undecorated" ) {
            if (window_properties.style == vera::ALLWAYS_ON_TOP)
                window_properties.style = vera::UNDECORATED_ALLWAYS_ON_TOP;
            else 
                window_properties.style = vera::UNDECORATED;
        }
        else if (   argument == "-headless"     || argument == "--headless" )                                   window_properties.style = vera::HEADLESS;
        else if (   argument == "-lenticular"   || argument == "--lenticular")                                  window_properties.style = vera::LENTICULAR;
        else if (   argument == "-f"            || argument == "-fullscreen"    || argument == "--fullscreen")  window_properties.style = vera::FULLSCREEN;
        else if (   argument == "-msaa"         || argument == "--msaa")                                        window_properties.msaa = 4;
        else if (   argument == "-ss"           || argument == "-screensaver"   || argument == "--screensaver") {
            window_properties.style = vera::FULLSCREEN;
            bScreensaverMode = true;
        }
        else if (   argument == "-major"        || argument == "--major" ) {
            if (++i < argc)
                window_properties.major = vera::toInt(std::string(argv[i]));
            else
                std::cout << "Argument '" << argument << "' should be followed by a the OPENGL MAJOR version. Skipping argument." << std::endl;
        }
        else if (   argument == "-minor"        || argument == "--minor" ) {
            if (++i < argc)
                window_properties.minor = vera::toInt(std::string(argv[i]));
            else
                std::cout << "Argument '" << argument << "' should be followed by a the OPENGL MINOR version. Skipping argument." << std::endl;
        }
        else if ( vera::haveExt(argument,"vert") || vera::haveExt(argument,"vs") ) {
            haveVertexShader = true;
        }
        else if ( vera::haveExt(argument,"frag") || vera::haveExt(argument,"fs") ) {
            haveFragmentShader = true;
        }
        else if ( ( vera::haveExt(argument,"ply") || vera::haveExt(argument,"PLY") ||
                    vera::haveExt(argument,"obj") || vera::haveExt(argument,"OBJ") ||
                    vera::haveExt(argument,"stl") || vera::haveExt(argument,"STL") ||
                    vera::haveExt(argument,"glb") || vera::haveExt(argument,"GLB") ||
                    vera::haveExt(argument,"gltf") || vera::haveExt(argument,"GLTF") ||
                    vera::haveExt(argument,"splat") || vera::haveExt(argument,"SPLAT") ) ) {
            haveGeometry = true;
        }
        else if (   argument == "-noncurses"|| argument == "--noncurses"    )   commands_ncurses = false;
        #if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
        // VERA reads VERA_GPU when it creates the window (after this pass)
        else if (   argument == "--gpu" ) {
            std::string gpu = ++i < argc ? std::string(argv[i]) : "";
            if (gpu == "auto" || gpu == "discrete" || gpu == "integrated") {
                // VERA restarts the app on the integrated GPU when the discrete one fails
                if (!getenv("VERA_GPU_FALLBACK"))
                    setenv("VERA_GPU", gpu.c_str(), 1);
            }
            else
                std::cerr << "Argument '" << argument << "' should be followed by auto, discrete or integrated. Skipping argument." << std::endl;
        }
        #endif
        #if !defined(__EMSCRIPTEN__)
        else if (   argument == "--mcp" ) {
            // stdin/stdout are used by the MCP protocol
            mcpMode = true;
            commands_ncurses = false;
        }
        else if (   argument == "--mcp-listen" ) {
            mcpListen = true;
        }
        else if (   argument == "--mcp-id" ) {
            if (++i < argc)
                mcpId = std::string(argv[i]);
            else
                std::cerr << "Argument '" << argument << "' should be followed by an <id>. Skipping argument." << std::endl;
        }
        #endif
        else if (   vera::haveExt(argument,"csv") || vera::haveExt(argument,"csv") ) {

        }
        else if (   vera::haveExt(argument,"hdr") || vera::haveExt(argument,"HDR") ||
                    vera::haveExt(argument,"exr") || vera::haveExt(argument,"EXR") ||
                    vera::haveExt(argument,"png") || vera::haveExt(argument,"PNG") ||
                    vera::haveExt(argument,"tga") || vera::haveExt(argument,"TGA") ||
                    vera::haveExt(argument,"psd") || vera::haveExt(argument,"PSD") ||
                    vera::haveExt(argument,"gif") || vera::haveExt(argument,"GIF") ||
                    vera::haveExt(argument,"bmp") || vera::haveExt(argument,"BMP") ||
                    vera::haveExt(argument,"jpg") || vera::haveExt(argument,"JPG") ||
                    vera::haveExt(argument,"jpeg") || vera::haveExt(argument,"JPEG") ||
                    vera::haveExt(argument,"mov") || vera::haveExt(argument,"MOV") ||
                    vera::haveExt(argument,"mp4") || vera::haveExt(argument,"MP4") ||
                    vera::haveExt(argument,"mpeg") || vera::haveExt(argument,"MPEG") ||
                    argument.rfind("/dev/", 0) == 0 ||
                    argument.rfind("http://", 0) == 0 ||
                    argument.rfind("https://", 0) == 0 ||
                    argument.rfind("rtsp://", 0) == 0 ||
                    argument.rfind("rtmp://", 0) == 0 ) {
            haveTextures = true;
        }
    }

    #ifndef __EMSCRIPTEN__
    if (displayHelp || (!haveVertexShader && !haveFragmentShader && !haveGeometry && !haveTextures)) {
        printUsage( argv[0] );
        // exit(0);
    }
    #endif

    // Declare global level commands
    commandsInit();
    vera::installCommandOutputRouter();

    // Initialize openGL context
    vera::initGL(window_properties);
    #ifndef __EMSCRIPTEN__
    if (window_properties.style != vera::HEADLESS) {
        vera::setWindowTitle("GlslViewer");

        #if defined(DRIVER_GLFW) && defined(PLATFORM_LINUX)
        int icon_width, icon_height; 
        unsigned char* icon_data = vera::loadPixelsBase64(icon_base64, &icon_width, &icon_height);
        vera::setWindowIcon(icon_data, icon_width, icon_height);
        #endif

    }
    // Start Console IN listener thread
    std::thread cinWatcher( &cinWatcherThread );
    
    #endif

    struct stat st;                         // for files to watch

    // SECOND parsing pass of arguments focus on the SANDBOX, 
    // by loading assets, setting up properties and excecuting commands
    for (int i = 1; i < argc ; i++){
        std::string argument = std::string(argv[i]);

        // Avoid parsing twice through windows properties arguments with values
        if (        argument == "-x"        || argument == "-y"             || 
                    argument == "-s"        || argument == "-size"          || argument == "--size"     ||
                    argument == "-w"        || argument == "-width"         || argument == "--width"    ||
                    argument == "-h"        || argument == "-height"        || argument == "--height"   ||
                #if defined(DRIVER_GBM) 
                    argument == "-d"        || argument == "-display"       || argument == "--display"  ||
                #endif
                #if !defined(DRIVER_GLFW)
                    argument == "-mouse"    || argument == "--mouse"        ||
                #endif
                    argument == "--major"   || argument == "--major"        || 
                    argument == "--minor"   || argument == "--minor"        ||
                    argument == "--gpu"     || argument == "--mcp-id" ) {
            i++;
        }
        
        // Avoid parsing twice through windows properties arguments without values
        else if (   argument == "-l"        || argument == "-life-coding"   || argument == "--life-coding"  ||
                    argument == "-f"        || argument == "-fullscreen"    || argument == "--fullscreen"   ||
                    argument == "-ss"       || argument == "-screensaver"   || argument == "--screensaver"  ||
                    argument == "-v"        || argument == "-version"       || argument == "--version" || 
                    argument == "-headless" || argument == "--headless"     || 
                    argument == "-help"     || argument == "--help"         ||
                    argument == "-msaa"     || argument == "--msaa"         || 
                    argument == "-undecorated"  || argument == "--undecorated" ||
                    argument == "--mcp"     || argument == "--mcp-listen" ) {
        }

        // Change internal states with no second parameter
        else if (   argument == "-noncurses"|| argument == "--noncurses"    )   commands_ncurses = false;
        else if (   argument == "-nocursor" || argument == "--nocursor"     )   sandbox.cursor = false;
        else if (   argument == "-verbose"  || argument == "--verbose"      )   sandbox.verbose = true;
        else if (   argument == "-fxaa"     || argument == "--fxaa"         )   sandbox.fxaa = true;
        else if (   argument == "-vFlip"    || argument == "--vFlip"        )   vFlip = false;
        else if (   argument == "-fullFps"  || argument == "--fullFps"      ) {
            bRunAtFullFps = true;
            vera::setFps(0);
        }
        // add define GCC style
        else if (   argument != "-D"        && argument.find("-D") == 0 ) {
            std::string define = std::string("define,") + argument.substr(2);
            commandsArgs.push_back(define);
        }
        // add include folder GCC style
        else if ( argument != "-I"          && argument.find("-I") == 0 ) {
            std::string include = argument.substr(2);
            sandbox.include_folders.push_back(include);
        }

        // Change internal states with using a second parameter
        // add define GCC style
        else if (   argument == "-D"        || argument == "-define"    || argument == "--define") {
            if (++i < argc) {
                std::string define = std::string("define,") + std::string(argv[i]);
                commandsArgs.push_back(define);
            }
            else 
                std::cout << "Argument '" << argument << "' should be followed by a define tag" << std::endl;
        }
        // add include folder GCC style
        else if (   argument == "-I"        || argument == "-include"   || argument == "--include") {
            if (++i < argc) {
                std::string include = std::string(argv[i]);
                sandbox.include_folders.push_back(include);
            }
            else 
                std::cout << "Argument '" << argument << "' should be followed by a include path" << std::endl;
        }
        else if (   argument == "-r"        || argument == "-fps"  || argument == "--fps" ) {
            if(++i < argc)
                vera::setFps( vera::toInt(std::string(argv[i])) );
            else
                std::cout << "Argument '" << argument << "' should be followed by a <pixels>. Skipping argument." << std::endl;
        }
        else if (   argument == "--time" ) {
            // fixed u_time for deterministic renders (same as `-e time,<seconds>`)
            if (++i < argc)
                commandsArgs.push_back("time," + std::string(argv[i]));
            else
                std::cout << "Argument '" << argument << "' should be followed by a <seconds>. Skipping argument." << std::endl;
        }
        else if (   argument == "-quilt"    || argument == "--quilt" ) {
            if (++i < argc)
                sandbox.quilt_resolution = vera::toInt(argv[i]);
            else
                std::cout << "Argument '" << argument << "' should be followed by a <quilt index type>" << std::endl;
        }
        else if (   argument == "-quilt_tile"    || argument == "--quilt_tile" ) {
            if (++i < argc)
                sandbox.quilt_tile = vera::toInt(argv[i]);
            else
                std::cout << "Argument '" << argument << "' should be followed by a <tile index type>" << std::endl;
        }
        else if (   argument == "-lenticular"   || argument == "--lenticular" ) {
            std::string calibration_file = "default";
            if (i+1 < argc) {
                calibration_file = std::string(argv[i+1]);
                if (vera::urlExists(calibration_file) && vera::haveExt(calibration_file,"json")) 
                    i++;
                else 
                    calibration_file = "default";
            } 
            else
                std::cout << "Argument '" << argument << "' should be followed by a path to calibration JSON file" << std::endl;

            sandbox.quilt_tile = -1;
            sandbox.lenticular = calibration_file;
            if (sandbox.quilt_resolution == -1) 
                sandbox.quilt_resolution = 0;
        }
        
        else if (   argument == "-p"        || argument == "-port"  || argument == "--port" ) {
            if(++i < argc)
                oscPort = vera::toInt(std::string(argv[i]));
            else
        #if defined(SUPPORT_OSC)
                std::cout << "Argument '" << argument << "' should be followed by an <osc_port>. Skipping argument." << std::endl;
        #else
                std::cout << "This version of GlslViewer wasn't compiled with OSC support" << std::endl;
        #endif
        }

        // Excecute COMMANDS
        else if (   argument == "-e" ) {
            if (++i < argc) {
                // `-e model,<name>,load,<path>` on the command line: register it
                // as a named geometry file so it loads at startup with the
                // others (loadAssets), instead of as a runtime load. Runtime
                // geometry loads (this command later on, or a hot-reload) can
                // intermittently black out the frame on macOS ("texture
                // unloadable"); the startup path doesn't.
                std::string cmd = std::string(argv[i]);
                std::vector<std::string> v = vera::split(cmd, ',');
                struct stat geom_st;
                if (v.size() >= 4 && v[0] == "model" && v[2] == "load") {
                    std::string path = v[3];
                    for (size_t k = 4; k < v.size(); k++)
                        path += "," + v[k];
                    std::string name = vera::toLower( vera::toUnderscore( vera::purifyString(v[1]) ) );
                    if (!name.empty() && stat(path.c_str(), &geom_st) == 0) {
                        WatchFile file;
                        file.type = GEOMETRY;
                        file.path = path;
                        file.lastChange = geom_st.st_mtime;
                        file.vFlip = false;
                        file.name = name;
                        files.push_back(file);
                        int idx = files.size()-1;
                        sandbox.geom_indices.push_back(idx);
                        if (sandbox.geom_index == -1)
                            sandbox.geom_index = idx;
                        continue;
                    }
                }
                commandsArgs.push_back(cmd);
            }
            else
                std::cout << "Argument '" << argument << "' should be followed by a <command>. Skipping argument." << std::endl;
        }
        else if (   argument == "-E" ) {
            if(++i < argc) {
                commandsArgs.push_back(std::string(argv[i]));
                commandsExit = true;
            }
            else
                std::cout << "Argument '" << argument << "' should be followed by a <command>. Skipping argument." << std::endl;
        }

        // LOAD ASSETS
        //

        //  load fragment shader 
        else if ( sandbox.frag_index == -1 && (vera::haveExt(argument,"frag") || vera::haveExt(argument,"fs") ) ) {
            if ( stat(argument.c_str(), &st) != 0 ) {
                std::cout << "File " << argv[i] << " not founded. Creating a default fragment shader with that name"<< std::endl;

                std::ofstream out(argv[i]);
                if (haveGeometry)
                    out << vera::getDefaultSrc(vera::FRAG_DEFAULT_SCENE);
                else if (haveTextures)
                    out << vera::getDefaultSrc(vera::FRAG_DEFAULT_TEXTURE);
                else 
                    out << vera::getDefaultSrc(vera::FRAG_DEFAULT);
                out.close();
            }

            WatchFile file;
            file.type = FRAG_SHADER;
            file.path = argument;
            file.lastChange = st.st_mtime;
            files.push_back(file);

            sandbox.frag_index = files.size()-1;

        }

        // load vertex shader
        else if ( sandbox.vert_index == -1 && ( vera::haveExt(argument,"vert") || vera::haveExt(argument,"vs") ) ) {
            if ( stat(argument.c_str(), &st) != 0 ) {
                std::cout << "File " << argv[i] << " not founded. Creating a default vertex shader with that name"<< std::endl;

                std::ofstream out(argv[i]);
                out << vera::getDefaultSrc(vera::VERT_DEFAULT_SCENE);
                out.close();
            }

            WatchFile file;
            file.type = VERT_SHADER;
            file.path = argument;
            file.lastChange = st.st_mtime;
            files.push_back(file);

            sandbox.vert_index = files.size()-1;
        }

        // load geometry (multiple geometry files can be combined, e.g. a mesh
        // together with a splat: they coexist in the scene, each namespaced by
        // its own file so the shared shader can branch per geometry)
        else if ( vera::haveExt(argument,"ply") || vera::haveExt(argument,"PLY") ||
                  vera::haveExt(argument,"obj") || vera::haveExt(argument,"OBJ") ||
                  vera::haveExt(argument,"stl") || vera::haveExt(argument,"STL") ||
                  vera::haveExt(argument,"glb") || vera::haveExt(argument,"GLB") ||
                  vera::haveExt(argument,"gltf") || vera::haveExt(argument,"GLTF") ||
                  vera::haveExt(argument,"splat") || vera::haveExt(argument,"SPLAT") ) {
            if ( stat(argument.c_str(), &st) != 0) {
                std::cerr << "Error watching file " << argument << std::endl;
            }
            else {
                WatchFile file;
                file.type = GEOMETRY;
                file.path = argument;
                file.lastChange = st.st_mtime;
                files.push_back(file);
                int idx = files.size()-1;
                sandbox.geom_indices.push_back(idx);
                if (sandbox.geom_index == -1)
                    sandbox.geom_index = idx;
            }
        }

        // load image 
        else if (   vera::haveExt(argument,"hdr") || vera::haveExt(argument,"HDR") ||
                    vera::haveExt(argument,"exr") || vera::haveExt(argument,"EXR") ||
                    vera::haveExt(argument,"png") || vera::haveExt(argument,"PNG") ||
                    vera::haveExt(argument,"tga") || vera::haveExt(argument,"TGA") ||
                    vera::haveExt(argument,"psd") || vera::haveExt(argument,"PSD") ||
                    vera::haveExt(argument,"gif") || vera::haveExt(argument,"GIF") ||
                    vera::haveExt(argument,"bmp") || vera::haveExt(argument,"BMP") ||
                    vera::haveExt(argument,"jpg") || vera::haveExt(argument,"JPG") ||
                    vera::haveExt(argument,"jpeg") || vera::haveExt(argument,"JPEG")) {

            if ( vera::haveWildcard(argument) ) {
                if ( sandbox.uniforms.addStreamingTexture("u_tex" + vera::toString(textureCounter), argument, vFlip, false) )
                    textureCounter++;
            }
            else if ( sandbox.uniforms.addTexture("u_tex" + vera::toString(textureCounter), argument, vFlip) )
                textureCounter++;
        } 
        // load cubemap image as enviroment lighting map but not display it
        else if ( argument == "-c" || argument == "-sh" ) {
            if(++i < argc) {
                argument = std::string(argv[i]);
                sandbox.uniforms.addCubemap("enviroment", argument);
                sandbox.uniforms.activeCubemap = sandbox.uniforms.cubemaps["enviroment"];
                commandsArgs.push_back("cubemap,on");
                commandsArgs.push_back("cubemap,off");
                sandbox.getSceneRender().showCubebox = false;
            }
            else
                std::cout << "Argument '" << argument << "' should be followed by a <environmental_map>. Skipping argument." << std::endl;
        }
        // load cubemap image and display it
        else if ( argument == "-C" ) {
            if(++i < argc)
            {
                argument = std::string(argv[i]);
                sandbox.uniforms.addCubemap("enviroment", argument);
                sandbox.uniforms.activeCubemap = sandbox.uniforms.cubemaps["enviroment"];
                commandsArgs.push_back("cubemap,on");
                sandbox.getSceneRender().showCubebox = true;
            }
            else
                std::cout << "Argument '" << argument << "' should be followed by a <environmental_map>. Skipping argument." << std::endl;
        }

        // load video device
        else if ( argument == "-video"  || argument == "--video" ) {
            if (++i < argc) {
                argument = std::string(argv[i]);
                if ( sandbox.uniforms.addStreamingTexture("u_tex" + vera::toString(textureCounter), argument, vFlip, true) )
                    textureCounter++;
            }
        }
        else if (   argument.rfind("/dev/", 0) == 0) {
            if ( sandbox.uniforms.addStreamingTexture("u_tex" + vera::toString(textureCounter), argument, vFlip, true) )
                textureCounter++;
        }

        // load video file
        else if (   vera::haveExt(argument,"mov") || vera::haveExt(argument,"MOV") ||
                    vera::haveExt(argument,"mp4") || vera::haveExt(argument,"MP4") ||
                    vera::haveExt(argument,"mkv") || vera::haveExt(argument,"MKV") ||
                    vera::haveExt(argument,"mpg") || vera::haveExt(argument,"MPG") ||
                    vera::haveExt(argument,"mpeg") || vera::haveExt(argument,"MPEG") ||
                    vera::haveExt(argument,"h264") ||
                    argument.rfind("http://", 0) == 0 ||
                    argument.rfind("https://", 0) == 0 ||
                    argument.rfind("rtsp://", 0) == 0 ||
                    argument.rfind("rtmp://", 0) == 0) {
            if ( sandbox.uniforms.addStreamingTexture("u_tex" + vera::toString(textureCounter), argument, vFlip, false) )
                textureCounter++;
        }
        
        else if ( argument == "-a"  || argument == "-audio"     || argument == "--audio") {
            std::string device_id = "-1"; //default device id
            // device_id is optional argument, not iterate yet
            if ((i + 1) < argc) {
                argument = std::string(argv[i + 1]);
                if (vera::isInt(argument)) {
                    device_id = argument;
                    i++;
                }
            }
            if ( sandbox.uniforms.addStreamingAudioTexture("u_tex" + vera::toString(textureCounter), device_id, vFlip, true) )
                textureCounter++;
        }

        // load CSV data for camera path 
        else if ( vera::haveExt(argument,"csv") || vera::haveExt(argument,"CSV") ) {
            sandbox.uniforms.addCameras(argument);
        }
        
        // load specific textures image/video but with a custom name
        else if ( argument.find("-") == 0 ) {
            std::string parameterPair = argument.substr( argument.find_last_of('-') + 1 );
            if(++i < argc) {
                argument = std::string(argv[i]);

                // If it's a video file, capture device, streaming url or Image sequence
                if (vera::haveExt(argument,"mov") || vera::haveExt(argument,"MOV") ||
                    vera::haveExt(argument,"mp4") || vera::haveExt(argument,"MP4") ||
                    vera::haveExt(argument,"mpeg") || vera::haveExt(argument,"MPEG") ||
                    argument.rfind("/dev/", 0) == 0 ||
                    argument.rfind("http://", 0) == 0 ||
                    argument.rfind("https://", 0) == 0 ||
                    argument.rfind("rtsp://", 0) == 0 ||
                    argument.rfind("rtmp://", 0) == 0 ||
                    vera::haveWildcard(argument) ) {
                    sandbox.uniforms.addStreamingTexture(parameterPair, argument, vFlip, false);
                }

                // if points to a folder
                else if ( vera::isFolder(argument) ) 
                    sandbox.uniforms.addStreamingTexture(parameterPair, argument, vFlip, false);

                // Load a sequence of uniform data
                else if ( vera::haveExt(argument,"csv") || vera::haveExt(argument,"CSV") )
                    sandbox.uniforms.addSequence(parameterPair, argument);
                
                // Else load it as a single texture
                else 
                    sandbox.uniforms.addTexture(parameterPair, argument, vFlip);
            }
            else
                std::cout << "Argument '" << argument << "' should be followed by a <texture>. Skipping argument." << std::endl;
        }
    }

    // Verbose GL context creation
    if (sandbox.verbose) {
        std::cout << "Specs:\n" << std::endl;
        std::cout << "  - Vendor: " <<  vera::getVendor() << std::endl;
        std::cout << "  - Renderer: " <<  vera::getRenderer() << std::endl;
        std::cout << "  - Version: " <<  vera::getGLVersion() << std::endl;
        std::cout << "  - GLSL version: " <<  vera::getGLSLVersion() << std::endl;
        std::cout << "  - Extensions: " <<  vera::getExtensions() << std::endl;

        std::cout << "  - Implementation limits: " << std::endl;
        int param;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &param);
        std::cout << "      + GL_MAX_TEXTURE_SIZE = " << param << std::endl;
    }

    #ifndef __EMSCRIPTEN__
    // If there is no shader nor geometry, exit
    if ( sandbox.frag_index == -1 && sandbox.vert_index == -1 && sandbox.geom_index == -1 ) {
        printUsage(argv[0]);
        // onExit();
        // exit(EXIT_FAILURE);
    }
    #endif

    // Add GLSLVIEWER <VERSION> define
    commandsArgs.push_back( "define,GLSLVIEWER," + vera::toString(GLSLVIEWER_VERSION_MAJOR) + vera::toString(GLSLVIEWER_VERSION_MINOR) + vera::toString(GLSLVIEWER_VERSION_PATCH) );

    // let sandbox load commands
    sandbox.commandsInit(commands);

    // Per-model textures (`model,<name>,texture,...`) flip like the scene's own
    sandbox.getSceneRender().textureFlip = vFlip;

    // Load files to sandbox
    sandbox.loadAssets(files);
    // if (sandbox.uniforms.models.size() > 0 ) {
    //     float area = sandbox.getSceneRender().getArea();
    //     sandbox.uniforms.setSunPosition( glm::vec3(0.0,area*10.0,area*10.0) );
    // }

    // EVENTs callbacks
    //
    vera::setMousePressCallback(    [&](float _x, float _y, int _button) {  sandbox.onMousePress(_x, _y, _button); } );
    vera::setMouseMoveCallback(     [&](float _x, float _y) {  sandbox.onMouseMove(_x, _y); } );
    vera::setMouseDragCallback(     [&](float _x, float _y, int _button) {  sandbox.onMouseDrag(_x, _y, _button); } );
    vera::setScrollCallback(        [&](float _yOffset) {                   sandbox.onScroll(_yOffset); } );
    vera::setWindowResizeCallback(  [&](int _newWidth, int _newHeight) { 
        sandbox.onWindowResize(_newWidth, _newHeight);
    } );

    vera::setMouseMoveCallback(         [&](float _x, float _y) { 
        if (bScreensaverMode) {
            if (sandbox.isReady()) {
                bKeepRunnig = false;
                bKeepRunnig.store(false);
            }
        }
    } );

    vera::setKeyPressCallback(          [&](int _key) { 
        if (bScreensaverMode) {
            bKeepRunnig = false;
            bKeepRunnig.store(false);
        }
        else {
            if (_key == 'q' || _key == 'Q') {
                bKeepRunnig = false;
                bKeepRunnig.store(false);
            }
            else if (_key == 'a' || _key == 'A') {
                commandsRun("axis,toggle");
                commandsRun("update");
            }
            else if (_key == 'b' || _key == 'B') {
                commandsRun("bboxes,toggle");
                commandsRun("update");
            }
            else if (_key == 'c' || _key == 'C') {
                sandbox.cursor = !sandbox.cursor;
                vera::setMouseVisibility(sandbox.cursor);
                commandsRun("update");
            }
            else if (_key == 'd' || _key == 'D') {
                sandbox.getSceneRender().dynamicShadows = !sandbox.getSceneRender().dynamicShadows;
                commandsRun("update");
            }
            else if (_key == 'f') {
                commandsRun("floor,toggle");
                commandsRun("update");
            }
            else if (_key == 'F') {
                vera::setFullscreen(!vera::isFullscreen());
                commandsRun("update");
            }
            else if (_key == 'g' || _key == 'G') {
                commandsRun("grid,toggle");
                commandsRun("update");
            }
            else if (_key == 'h' || _key == 'H') {
                sandbox.help = !sandbox.help;
                commandsRun("update");
            }
            else if (_key == 'i' || _key == 'I') {
                commandsRun("plot,toggle");
                commandsRun("update");
            }
            #if !defined(PLATFORM_WINDOWS) || !defined(DRIVER_GLFW)
            else if (_key == 'o' || _key == 'O') {
                if (sandbox.frag_index != -1) {
                    std::string cmd = "open " + files[sandbox.frag_index].path;
                    system( cmd.c_str() );
                }

                if (sandbox.vert_index != -1) {
                    std::string cmd = "open " + files[sandbox.vert_index].path;
                    system( cmd.c_str() );
                }
            }
            #endif
            else if (_key == 'p' || _key == 'P') {
                commandsRun("buffers,toggle");
                commandsRun("update");
            }
            else if (_key == 'r' || _key == 'R') {
                commandsRun("streams,restart");
            }
            else if (_key == 's' || _key == 'S') {
                commandsRun("sky,toggle");
                commandsRun("update");
            }
            else if (_key == 't' || _key == 'T') {
                commandsRun("textures,toggle");
                commandsRun("update");
            }
            else if (_key == 'v' || _key == 'V') {
                sandbox.verbose = !sandbox.verbose;
                commandsRun("update");
            }
            else if (_key == 32) {
                commandsRun(std::string("streams,") + std::string( bStreamsPlaying ? "stop" : "play" ));
                bStreamsPlaying = !bStreamsPlaying;
            }
            else if (_key == 48) {
                commandsRun("camera,default");
                commandsRun("update");
            }
            else if (_key >= 49 && _key <= 57) {
                commandsRun(std::string("camera,") + vera::toString(_key - 49));
                commandsRun("update");
            }
            // Basic camera controls 
            else if (_key == VERA_KEY_LEFT) {
                commandsRun("camera_move,-0.1, 0, 0");
            } else if (_key == VERA_KEY_RIGHT) {
                commandsRun("camera_move,0.1, 0, 0");
            } else if (_key == VERA_KEY_UP) {
                commandsRun("camera_move,0, 0, 0.1");   
            } else if (_key == VERA_KEY_DOWN) {
                commandsRun("camera_move,0, 0, -0.1");
            }
        }
    } );
    vera::setDropCallback(    [&](int _count, const char** _paths) {    
        for (int i = 0;  i < _count;  i++) {
            loadFile( std::string(_paths[i]) );
        }
    } );

#if defined(__EMSCRIPTEN__)
    // On the browser (WASM/EMSCRIPTEN)

    //  - Request animation loop on browser
    emscripten_request_animation_frame_loop(loop, 0);

    //  - Make sure it's at the right canvas size
    double width,  height;
    emscripten_get_element_css_size("#canvas", &width, &height);
    vera::setWindowSize(width, height);

    //  - init WebXR
    webxr_init(
        /* Frame callback */
        [](void* _userData, int, WebXRRigidTransform* _headPose, WebXRView* _views, int _viewCount) {
            GlslViewer* sbox = (GlslViewer*)_userData;

            vera::updateGL();

            glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT );

            if (sbox->isReady() && commandsArgs.size() > 0) {
                for (size_t i = 0; i < commandsArgs.size(); i++)
                    commandsRun(commandsArgs[i]);
                
                commandsArgs.clear();
            }

            vera::Camera* cam = sbox->uniforms.activeCamera;
            if (cam == nullptr)
                return;

            webxr_set_projection_params(cam->getNearClip(), cam->getFarClip());
            sbox->renderPrep();

            glm::vec3 cam_pos = cam->getPosition();
            glm::vec3 head_pos = glm::make_vec3(_headPose->position);

            for(int viewIndex = 0; viewIndex < _viewCount; viewIndex++) {

                WebXRView view = _views[ viewIndex];
                glViewport( view.viewport[0], view.viewport[1], view.viewport[2], view.viewport[3] );
                cam->setViewport(view.viewport[2], view.viewport[3]);
                glm::mat4 t = glm::translate(glm::mat4(1.), glm::make_vec3(view.viewPose.position) + head_pos );
                glm::mat4 r = glm::toMat4( glm::quat(view.viewPose.orientation[3], view.viewPose.orientation[0], view.viewPose.orientation[1], view.viewPose.orientation[2]) );
                // cam->setTransformMatrix( glm::translate( glm::inverse(t * r), cam_pos) );
                cam->setTransformMatrix( glm::inverse(t * r) );
                cam->setProjection( glm::make_mat4(view.projectionMatrix) );

                sbox->render();
                // sbox->renderUI();
            } 

            sbox->renderPost();
            sbox->renderDone();
            vera::renderGL();

            cam->setPosition(cam_pos);
        },

        /* Session start callback */
        [](void* _userData, int _mode) {
            std::cout << "Session START callback" << std::endl;
            vera::setXR((vera::XrMode)_mode);

            GlslViewer* sbox = (GlslViewer*)_userData;
            sbox->addDefine("PLATFORM_WEBXR", vera::toString(_mode));

            // // TODO: select START/END callbacks
            // webxr_set_select_start_callback([](WebXRInputSource *_inputSource, void *_userData) { 
            //     printf("select_start_callback\n"); 
            // }, _userData);

            // webxr_set_select_end_callback([](WebXRInputSource *_inputSource, void *_userData) { 
            //     printf("select_end_callback\n");

            // }, _userData);
        },

        /* Session end callback */
        [](void* _userData, int _mode) {
            std::cout << "Session END callback" << std::endl;
            vera::setXR(vera::NONE_XR_MODE);
            emscripten_request_animation_frame_loop(loop, _userData);    
        },

        /* Error callback */
        [](void* _userData, int _error) {
            switch (_error){
                case WEBXR_ERR_API_UNSUPPORTED:
                    // std::cout << "WebXR unsupported in this browser." << std::endl;
                    break;
                case WEBXR_ERR_GL_INCAPABLE:
                    std::cout << "GL context cannot be used to render to WebXR" << std::endl;
                    break;
                case WEBXR_ERR_SESSION_UNSUPPORTED:
                    std::cout << "VR not supported on this device" << std::endl;
                    break;
                default:
                    std::cout << "Unknown WebXR error with code" << std::endl;
                }
        },
        /* userData */
        &sandbox);

        vera::requestXR(vera::VR_MODE);

#else

    #if defined(PLATFORM_RPI)
    vera::setWindowVSync(false);
    #else
    vera::setWindowVSync(true);
    #endif

    // Start watchers
    std::thread fileWatcher( &fileWatcherThread );

    // OSC
    #if defined(SUPPORT_OSC)
    lo::ServerThread oscServer(oscPort);
    oscServer.set_callbacks( [&st](){
        std::cout << "// Listening for OSC commands on port:" << oscPort << std::endl;
    }, [](){});
    oscServer.add_method(0, 0, [](const char *path, lo::Message m) {
        std::string line;
        std::vector<std::string> address = vera::split(std::string(path), '/');
        for (size_t i = 0; i < address.size(); i++)
            line +=  ((i != 0) ? "," : "") + address[i];

        std::string types = m.types();
        lo_arg** argv = m.argv(); 
        lo_message msg = m;
        for (size_t i = 0; i < types.size(); i++) {
            if ( types[i] == 's')
                line += "," + std::string( (const char*)argv[i] );
            else if (types[i] == 'i')
                line += "," + vera::toString(argv[i]->i);
            else
                line += "," + vera::toString(argv[i]->f);
        }

        if (sandbox.verbose)
            std::cout << line << std::endl;
            
        commandsRun(line, oscMutex);
    });

    if (oscPort > 0) {
        oscServer.start();
    }
    #endif

    if (sandbox.verbose) {
        std::cout << "\nRunning on:\n" << std::endl;
        std::cout << "  - Vendor:       " << vera::getVendor() << std::endl;
        std::cout << "  - Version:      " << vera::getGLVersion() << std::endl;
        std::cout << "  - Renderer:     " << vera::getRenderer() << std::endl;
        std::cout << "  - GLSL version: " << vera::getGLSLVersion() << std::endl;
        std::cout << "  - Extensions:   " << vera::getExtensions() << std::endl;

        std::cout << "\nImplementation limits:\n" << std::endl;
        int param;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &param);
        std::cout << "  - GL_MAX_TEXTURE_SIZE = " << param << std::endl;
    }

    if (mcpMode || mcpListen)
        mcpInit();

    // Render Loop
    while (vera::isGL() && bKeepRunnig.load())
        loop();

    // Stop the fileWatcher thread and wait for it to finish BEFORE tearing down
    // scene resources. onFileChange() (run from that thread) can add/replace
    // entries in Scene::textures; if onExit()'s clearTextures() runs while the
    // watcher is still mid-reload, the two threads race on the same map and
    // corrupt it, crashing on quit.
    bKeepRunnig.store(false);
    fileWatcher.join();

    onExit();

    // Force cinWatcher to finish (because is waiting for input)
    #ifndef PLATFORM_WINDOWS
    pthread_t cinHandler = cinWatcher.native_handle();
    pthread_cancel( cinHandler );
    #endif

    #if defined(SUPPORT_NCURSES)
    endwin();
    #endif

    exit(0);
#endif

    return 1;
}

// Events
//============================================================================
void commandsRun(const std::string &_cmd) { commandsRun(_cmd, commandsMutex); }
void commandsRun(const std::string &_cmd, std::mutex &_mutex) {
    vera::CommandResult result = vera::runCommand(commands, _cmd, &_mutex, commandsFallback);
    if (!result.ok() && !result.error.empty())
        std::cerr << result.error << std::endl;
}

vera::CommandResult commandsExecute(const std::string &_cmd) {
    return vera::executeCommand(commands, _cmd, &commandsMutex, commandsFallback);
}

// If no command match the line, maybe the user is trying to define the content of a uniform (ex: u_value,1.0,0.5)
bool commandsFallback(const std::string &_cmd) {
    return sandbox.uniforms.parseLine(_cmd);
}

void commandsInit() {
    
    // Scene commands
    // 
    commands.push_back(Command("help", [&](const std::string& _line){
        if (_line == "help") {
            std::cout << "Use:\n        help,<one_of_the_following_commands>" << std::endl;
            for (size_t i = 0; i < commands.size(); i++) {
                if (i%4 == 0)
                    std::cout << std::endl;
                if (commands[i].trigger != "help")
                    std::cout << std::left << std::setw(16) << commands[i].trigger << " ";
            } 
            std::cout << std::endl;
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2) {
                for (size_t i = 0; i < commands.size(); i++) {
                    if (commands[i].trigger == values[1]) {
                        std::cout << commands[i].trigger << std::left << std::setw(16) << "   " << commands[i].description << std::endl;
                    }
                }
                return true;
            }
        }
        return false;
    },
    "help,<command>", "print help for one or all command", false));

    commands.push_back(Command("version", [&](const std::string& _line){ 
        if (_line == "version") {
            std::cout << version << std::endl;
            return true;
        }
        return false;
    },
    "version", "return glslViewer version", false));

    commands.push_back(Command("about", [&](const std::string& _line){ 
        if (_line == "about") {
            std::cout << about << std::endl;
            return true;
        }
        return false;
    },
    "about", "about glslViewer", true));

    commands.push_back(Command("window_size", [&](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 1) {
            std::cout << vera::getWindowWidth() << ',' << vera::getWindowHeight() << std::endl;
            return true;
        }
        else if (values.size() == 3) {
            int width = vera::toInt(values[1]);
            int height = vera::toInt(values[2]);
            if (width < 1 || height < 1 || width > 16384 || height > 16384) {
                std::cerr << "window_size expects a width and height between 1 and 16384" << std::endl;
                return false;
            }
            pendingWindowHeight.store(height);
            pendingWindowWidth.store(width);
            return true;
        }
        return false;
    },
    "window_size[,<width>,<height>]", "return or set the size of the window (applied on the next frame)", false));

    commands.push_back(Command("stats", [&](const std::string& _line){
        if (_line == "stats") {
            std::cout << FrameStats::toString(frameStats.report());
            return true;
        }
        else if (_line == "stats,json") {
            std::cout << frameStats.report().dump() << std::endl;
            return true;
        }
        else if (_line == "stats,reset") {
            frameStats.reset();
            return true;
        }
        return false;
    },
    "stats[,reset|json]", "rolling render statistics of the last frames in ms: time between frames, CPU time and GPU time (when supported). Frames only render when something changes, use fullFps,on to benchmark", false));

    commands.push_back(Command("window_width", [&](const std::string& _line){ 
        if (_line == "window_width") {
            std::cout << vera::getWindowWidth() << std::endl;
            return true;
        }
        return false;
    },
    "window_width", "return the width of the windows", false));

    commands.push_back(Command("window_height", [&](const std::string& _line){ 
        if (_line == "window_height") {
            std::cout << vera::getWindowHeight() << std::endl;
            return true;
        }
        return false;
    },
    "window_height", "return the height of the windows", false));

    commands.push_back(Command("screen_size", [&](const std::string& _line){ 
        if (_line == "screen_size") {
            std::cout << vera::getDisplayWidth() << ',' << vera::getDisplayHeight()<< std::endl;
            return true;
        }
        return false;
    },
    "screen_size", "return the screen size", false));

    commands.push_back(Command("viewport", [&](const std::string& _line){ 
        if (_line == "viewport") {
            glm::ivec4 viewport = vera::getViewport();
            std::cout << viewport.x << ',' << viewport.y << ',' << viewport.z << ',' << viewport.w << std::endl;
            return true;
        }
        return false;
    },
    "viewport", "return the viewport size", false));

    commands.push_back(Command("mouse", [&](const std::string& _line) { 
        std::vector<std::string> values = vera::split(_line,',');
        if (_line == "mouse") {
            std::cout << vera::getMouseX() << "," << vera::getMouseY() << std::endl;
            return true;
        }
        else if (values[1] == "capture") {
            captureMouse(true);
            return true;
        }
        return false;
    },
    "mouse", "return the mouse position", false));

    commands.push_back(Command("delta", [&](const std::string& _line){ 
        if (_line == "delta") {
            // Force the output in floats
            std::cout << std::setprecision(6) << vera::getDelta() << std::endl;
            return true;
        }
        return false;
    },
    "delta", "return u_delta, the secs between frames", false));

    commands.push_back(Command("date", [&](const std::string& _line){ 
        if (_line == "date") {
            // Force the output in floats
            glm::vec4 date = vera::getDate();
            std::cout << date.x << ',' << date.y << ',' << date.z << ',' << date.w << std::endl;
            return true;
        }
        return false;
    },
    "date", "return u_date as YYYY, M, D and Secs", false));

    commands.push_back(Command("files", [&](const std::string& _line){ 
        if (_line == "files") {
            for (size_t i = 0; i < files.size(); i++) { 
                std::cout << std::setw(2) << i << "," << std::setw(12) << vera::toString(files[i].type) << "," << files[i].path << std::endl;
            }
            return true;
        }
        return false;
    },
    "files", "return a list of files", false));
    
    commands.push_back(Command("screenshot", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            sandbox.requestScreenshot(values[1]);
            return true;
        }
        else if (values.size() == 3) {
            if (!sandbox.getPassFbo(values[2])) {
                std::string names;
                for (const std::string& name : sandbox.getPassNames())
                    names += (names.empty() ? "" : ", ") + name;
                std::cerr << "Unknown render pass '" << values[2] << "'. Available: " << (names.empty() ? "none" : names) << std::endl;
                return false;
            }
            sandbox.requestScreenshot(values[1], values[2]);
            return true;
        }
        return false;
    },
    "screenshot[,<filename>[,<pass>]]", "saves a screenshot to a filename, or one of the render passes (ex: u_buffer0, u_doubleBuffer0, u_scene, u_sceneNormal, u_scenePosition)", false, vera::COMMAND_WRITES_FILES));

    commands.push_back(Command("sequence", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() >= 3) {
            float from = vera::toFloat(values[1]);
            float to = vera::toFloat(values[2]);
            float fps = 24.0;

            if (values.size() == 4)
                fps = vera::toFloat(values[3]);

            if (from >= to) {
                from = 0.0;
            }

            commandsMutex.lock();
            sandbox.fastForwardCamera(from);
            recordingStartSecs(from, to, fps);
            commandsMutex.unlock();

            float pct = 0.0f;
            while (pct < 1.0f) {
                // get progres.
                commandsMutex.lock();
                pct = getRecordingPercentage();
                commandsMutex.unlock();

                console_draw_pct(pct);

                std::this_thread::sleep_for(std::chrono::milliseconds( vera::getRestMs() ));
            }
            return true;
        }
        return false;
    },
    "sequence,<from_sec>,<to_sec>[,<fps>]","save a PNG sequence <from_sec> <to_sec> at <fps> (default: 24)", false, vera::COMMAND_WRITES_FILES | vera::COMMAND_BLOCKING));

    commands.push_back(Command("secs", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() >= 3) {
            float from = vera::toFloat(values[1]);
            float to = vera::toFloat(values[2]);
            float fps = 24.0;

            if (values.size() == 4)
                fps = vera::toFloat(values[3]);

            if (from >= to) {
                from = 0.0;
            }

            commandsMutex.lock();
            sandbox.fastForwardCamera(from);
            recordingStartSecs(from, to, fps);
            commandsMutex.unlock();

            float pct = 0.0f;
            while (pct < 1.0f) {
                // get progres.
                commandsMutex.lock();
                pct = getRecordingPercentage();
                commandsMutex.unlock();

                console_draw_pct(pct);

                std::this_thread::sleep_for(std::chrono::milliseconds( vera::getRestMs() ));
            }
            return true;
        }
        return false;
    },
    "secs,<A>,<B>[,<fps>]","saves a sequence of images from second A to second B at <fps> (default: 24)", false));

    commands.push_back(Command("frames", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() >= 3) {
            int from = vera::toInt(values[1]);
            int to = vera::toInt(values[2]);
            float fps = 24.0;

            if (values.size() == 4)
                fps = vera::toFloat(values[3]);

            if (from >= to)
                from = 0.0;

            commandsMutex.lock();
            recordingStartFrames(from, to, fps);
            commandsMutex.unlock();

            float pct = 0.0f;
            while (pct < 1.0f) {

                // Check progres.
                commandsMutex.lock();
                pct = getRecordingPercentage();
                commandsMutex.unlock();
                
                console_draw_pct(pct);

                std::this_thread::sleep_for(std::chrono::milliseconds( vera::getRestMs() ));
            }
            return true;
        }
        return false;
    },
    "frames,<A>,<B>[,<fps>]","saves a sequence of images from frame <A> to <B> at <fps> (default: 24)", false));

    #if defined(SUPPORT_LIBAV) && !defined(PLATFORM_RPI)
    commands.push_back(Command("record", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() >= 3) {
            RecordingSettings settings;
            settings.src_width = vera::getWindowWidth();
            settings.src_height = vera::getWindowHeight();
            settings.src_fps = vera::getFps();
            float pd = vera::getDisplayPixelRatio();

            settings.trg_path = values[1];
            float from = 0;
            float to = 0.0;
            
            if (values.size() > 2)
                from = vera::toFloat(values[2]);

            if (values.size() > 3)
                to = vera::toFloat(values[3]);
            else
                to = vera::toFloat(values[2]);

            if (from >= to)
                from = 0.0;

            if (from == 0.0)
                sandbox.uniforms.setStreamsRestart();

            settings.trg_fps = 24.0f;
            if (values.size() > 4)
                settings.trg_fps = vera::toFloat(values[4]);

            settings.trg_width = (int)(settings.src_width);
            settings.trg_height = (int)(settings.src_height);

            bool valid = false;
            if (vera::haveExt(values[1], "mp4") || vera::haveExt(values[1], "MP4") ) {
                settings.trg_width = vera::roundTo( settings.trg_width, 2);
                settings.trg_height = vera::roundTo( settings.trg_height , 2);

                valid = true;
                settings.trg_args = "-r " + vera::toString( settings.trg_fps );
                settings.trg_args += " -c:v libx264";
                // settings.trg_args += " -b:v 20000k";
                settings.trg_args += " -vf \"vflip,fps=" + vera::toString(settings.trg_fps);
                if (pd > 1)
                    settings.trg_args += ",scale=" + vera::toString(settings.trg_width,0) + ":" + vera::toString(settings.trg_height,0) + ":flags=lanczos";
                settings.trg_args += "\"";
                settings.trg_args += " -crf 10";
                settings.trg_args += " -pix_fmt yuv420p";
                settings.trg_args += " -fps_mode cfr";
                settings.trg_args += " -g 1";
            }
            else if (vera::haveExt(values[1], "gif") || vera::haveExt(values[1], "GIF") ) {;
                settings.trg_width = vera::roundTo( (int)((settings.trg_width/pd)/2), 2);
                settings.trg_height = vera::roundTo( (int)((settings.trg_height/pd)/2), 2);

                valid = true;
                settings.trg_args = " -vf \"vflip,fps=" + vera::toString(settings.trg_fps);
                if (pd > 1)
                    settings.trg_args += ",scale=" + vera::toString((float)settings.trg_width,0) + ":" + vera::toString((float)settings.trg_height,0) + ":flags=lanczos";
                settings.trg_args += ",split[s0][s1];[s0]palettegen[p];[s1][p]paletteuse\"";
                settings.trg_args += " -loop 0";
            }

            if (valid) {
                commandsMutex.lock();
                sandbox.fastForwardCamera(from);
                const bool started = recordingPipeOpen(settings, from, to);
                commandsMutex.unlock();
                if (!started)
                    return false;

                float pct = 0.0f;
                while (pct < 1.0f) {
                    commandsMutex.lock();
                    pct = getRecordingPercentage();
                    commandsMutex.unlock();

                    console_draw_pct(pct);
                    std::this_thread::sleep_for(std::chrono::milliseconds( vera::getRestMs() ));
                }
                commandsMutex.lock();
                recordingPipeClose();
                const bool failed = recordingPipeFailed();
                commandsMutex.unlock();
                return !failed;
            }

            return true;
        }
        return false;
    },
    "record,<file>,<A>,<B>[,<fps>]","record a video from second <A> to second <B> at <fps> (default: 24.0f)", false, vera::COMMAND_WRITES_FILES | vera::COMMAND_BLOCKING));
    #endif

    // General environment commands
    //
    commands.push_back(Command("fullFps", [&](const std::string& _line){
        if (_line == "fullFps") {
            std::string rta = bRunAtFullFps ? "on" : "off";
            std::cout <<  rta << std::endl; 
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            bool on;
            if (values.size() == 2 && vera::parseBool(values[1], on)) {
                commandsMutex.lock();
                bRunAtFullFps = on;
                vera::setFps(0);
                commandsMutex.unlock();
                return true;
            }
        }
        return false;
    },
    "fullFps[,on|off]", "go to full FPS or not", false));

    commands.push_back(Command("fps", [&](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            commandsMutex.lock();
            vera::setFps( vera::toInt(values[1]) );
            commandsMutex.unlock();
            return true;
        }
        else {
            // Force the output in floats
            std::cout << std::setprecision(6) << vera::getFps() << std::endl;
            return true;
        }
        return false;
    },
    "fps", "return or set the amount of frames per second", false));

    commands.push_back(Command("vsync", [&](const std::string& _line){
        std::vector<std::string> values = vera::split(_line,',');
        bool on;
        if (values.size() == 2 && vera::parseBool(values[1], on)) {
            commandsMutex.lock();
            vera::setWindowVSync(on);
            commandsMutex.unlock();
            return true;
        }
        return false;
    },
    "vsync[,on|off]", "set VSync on/off. It's on by default.", false));

    commands.push_back(Command("cursor", [&](const std::string& _line){
        if (_line == "cursor") {
            std::string rta = sandbox.cursor ? "on" : "off";
            std::cout <<  rta << std::endl; 
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            bool on;
            if (values.size() == 2 && vera::parseBool(values[1], on)) {
                commandsMutex.lock();
                sandbox.cursor = on;
                commandsMutex.unlock();
                return true;
            }
        }
        return false;
    },
    "cursor[,on|off]", "show/hide cursor", false));

    commands.push_back(Command("pixel_density", [&](const std::string& _line){ 
        if (_line == "pixel_density") {
            std::cout << vera::getDisplayPixelRatio() << std::endl;
            return true;
        }
        // else {
        //     std::vector<std::string> values = vera::split(_line,',');
        //     if (values.size() == 2) {
        //         commandsMutex.lock();
        //         vera::setPixelDensity( vera::toFloat(values[1]) );
        //         commandsMutex.unlock();
        //         return true;
        //     }
        // }
        return false;
    },
    // "pixel_density[,<pixel_density>]", "return or set pixel density", false));
    "pixel_density", "return pixel density", false));

    // Shader commands
    //

    commands.push_back( Command("dependencies", [&](const std::string& _line){ 
        if (_line == "dependencies") {
            for (size_t i = 0; i < files.size(); i++) { 
                if (files[i].type == GLSL_DEPENDENCY) {
                    std::cout << files[i].path << std::endl;
                }   
            }
            return true;
        }
        else if (_line == "dependencies,frag") {
            sandbox.printDependencies(FRAGMENT);
            return true;
        }
        else if (_line == "dependencies,vert") {
            sandbox.printDependencies(VERTEX);
            return true;
        }
        return false;
    },
    "dependencies[,<vert|frag>]", "returns all the dependencies of the vertex o fragment shader or both", false));

    commands.push_back(Command("frag", [&](const std::string& _line){ 
        if (_line == "frag") {
            std::cout << sandbox.getSource(FRAGMENT) << std::endl;
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2) {
                if (vera::isDigit(values[1])) {
                    // Line number
                    size_t lineNumber = vera::toInt(values[1]) - 1;
                    std::vector<std::string> lines = vera::split(sandbox.getSource(FRAGMENT),'\n', true);
                    if (lineNumber < lines.size()) {
                        std::cout << lineNumber + 1 << " " << lines[lineNumber] << std::endl; 
                    }
                    
                }
                else {
                    // Write shader into a file
                    std::ofstream out(values[1]);
                    out << sandbox.getSource(FRAGMENT);
                    out.close();
                }
                return true;
            }
            else if (values.size() > 2) {
                std::vector<std::string> lines = vera::split(sandbox.getSource(FRAGMENT),'\n', true);
                for (size_t i = 1; i < values.size(); i++) {
                    size_t lineNumber = vera::toInt(values[i]) - 1;
                    if (lineNumber < lines.size()) {
                        std::cout << lineNumber + 1 << " " << lines[lineNumber] << std::endl; 
                    }
                }
                return true;
            }
        }
        return false;
    },
    "frag[,<filename>]", "returns or save the fragment shader source code", false, vera::COMMAND_WRITES_FILES));

    commands.push_back(Command("vert", [&](const std::string& _line){ 
        if (_line == "vert") {
            std::cout << sandbox.getSource(VERTEX) << std::endl;
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2) {
                if (vera::isDigit(values[1])) {
                    // Line number
                    size_t lineNumber = vera::toInt(values[1]) - 1;
                    std::vector<std::string> lines = vera::split(sandbox.getSource(VERTEX),'\n', true);
                    if (lineNumber < lines.size()) {
                        std::cout << lineNumber + 1 << " " << lines[lineNumber] << std::endl; 
                    }
                    
                }
                else {
                    // Write shader into a file
                    std::ofstream out(values[1]);
                    out << sandbox.getSource(VERTEX);
                    out.close();
                }
                return true;
            }
            else if (values.size() > 2) {
                std::vector<std::string> lines = vera::split(sandbox.getSource(VERTEX),'\n', true);
                for (size_t i = 1; i < values.size(); i++) {
                    size_t lineNumber = vera::toInt(values[i]) - 1;
                    if (lineNumber < lines.size()) {
                        std::cout << lineNumber + 1 << " " << lines[lineNumber] << std::endl; 
                    }
                }
                return true;
            }
        }
        return false;
    },
    "vert[,<filename>]", "returns or save the vertex shader source code", false, vera::COMMAND_WRITES_FILES));

    // model,<name>,load,<path>: load a geometry file under its own model name,
    // so the same file can be placed several times (instances), e.g.
    //   model,skull_b,load,assets/skull.obj  then  model,skull_b,position,0.3,0,0
    // The rest of the `model,<name>,...` family (transforms, per-model defines,
    // visibility...) lives in SceneRender::modelCommand().
    commands.push_back( Command("model", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() < 4 || values[0] != "model" || values[2] != "load")
            return false;
        std::string path = values[3];
        for (size_t i = 4; i < values.size(); i++)
            path += "," + values[i];    // tolerate commas in the path
        filesMutex.lock();
        bool ok = sandbox.addGeometry(files, path, values[1]);
        filesMutex.unlock();
        // Natively commands run on the console thread: wait for the render
        // thread to load it, so following commands (-e ...) can address it.
        if (ok)
            sandbox.waitForGeometry();
        return ok;
    },
    "model,<name>,load,<path>", "load a geometry file (again) under its own model name", false, vera::COMMAND_BLOCKING));

    commands.push_back( Command("define", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            std::vector<std::string> v = vera::split(values[1],' ');
            if (v.size() > 1)
                sandbox.addDefine( v[0], v[1] );
            else
                sandbox.addDefine( v[0] );
            return true;
        }
        else if (values.size() == 3) {
            sandbox.addDefine( values[1], values[2] );
            return true;
        }
        return false;
    },
    "define,<KEYWORD>[,<VALUE>]", "add a define to the shader", false));

    commands.push_back( Command("undefine", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            sandbox.delDefine( values[1] );
            return true;
        }
        return false;
    },
    "undefine,<KEYWORD>", "remove a define on the shader", false));


    // Add 3D objects
    //
    commands.push_back(Command("plane", [&](const std::string & line) {
        std::vector<std::string> values = vera::split(line,',');
        int resolution = 512;

        if (values.size() > 1)
            resolution  = vera::toInt(values[1]);

        float size_f = resolution;
        vera::Mesh plane = vera::planeMesh(1.0f, 1.0f, resolution, resolution);
            
        // Add Model with pcl mesh
        sandbox.loadModel( new vera::Model("plane", plane) );

        #if defined(__EMSCRIPTEN__)
        // Commands are parse in the main GL loop in EMSCRIPTEN,
        // there is no risk to reload shaders outside main GL thread
        sandbox.resetShaders(files);
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        sandbox.getSceneRender().loadScene(sandbox.uniforms);
        #else
        // Initialize SceneRender commands before triggering reload
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        // Reloading shaders can't be done directly on multi-thread (event thread)
        // to solve that, we trigger reloading by flagging changes on all files
        // witch signal the main GL thread to reload assets
        for (size_t i = 0; i < files.size(); i++)
            files[i].lastChange = 0;
        #endif

        return true;
    }, "plane[,<RESOLUTION>]", "add a plane"));

    commands.push_back(Command("pcl_plane", [&](const std::string & line) {
        std::vector<std::string> values = vera::split(line,',');
        int resolution = 512;

        if (values.size() > 1)
            resolution  = vera::toInt(values[1]);

        float size_f = resolution;
        vera::Mesh pcl;
        pcl.setDrawMode(vera::POINTS);
        for (int y = 0; y < resolution; y++) 
            for (int x = 0; x < resolution; x++)
                pcl.addVertex(glm::vec3(x/size_f, y/size_f, 0.0f));
            
        // Add Model with pcl mesh
        sandbox.loadModel( new vera::Model("point_cloud_plane", pcl) );

        #if defined(__EMSCRIPTEN__)
        // Commands are parse in the main GL loop in EMSCRIPTEN,
        // there is no risk to reload shaders outside main GL thread
        sandbox.resetShaders(files);
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        sandbox.getSceneRender().loadScene(sandbox.uniforms);
        #else
        // Initialize SceneRender commands before triggering reload
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        // Reloading shaders can't be done directly on multi-thread (event thread)
        // to solve that, we trigger reloading by flagging changes on all files
        // witch signal the main GL thread to reload assets
        for (size_t i = 0; i < files.size(); i++)
            files[i].lastChange = 0;
        #endif

        return true;
    }, "pcl_plane[,<RESOLUTION>]", "add a pointcloud plane"));

    commands.push_back(Command("sphere", [&](const std::string & line) {
        std::vector<std::string> values = vera::split(line,',');
        int resolution = 24;

        if (values.size() > 1)
            resolution  = vera::toInt(values[1]);
            
        sandbox.loadModel( new vera::Model("sphere", vera::sphereMesh(resolution) ) );

        #if defined(__EMSCRIPTEN__)
        // Commands are parse in the main GL loop in EMSCRIPTEN,
        // there is no risk to reload shaders outside main GL thread
        sandbox.resetShaders(files);
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        sandbox.getSceneRender().loadScene(sandbox.uniforms);
        #else
        // Initialize SceneRender commands before triggering reload
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        // Reloading shaders can't be done directly on multi-thread (event thread)
        // to solve that, we trigger reloading by flagging changes on all files
        // witch signal the main GL thread to reload assets
        for (size_t i = 0; i < files.size(); i++)
            files[i].lastChange = 0;
        #endif

        return true;
    }, "sphere[,<RESOLUTION>]", "add sphere mesh"));

    commands.push_back(Command("pcl_sphere", [&](const std::string & line) {
        std::vector<std::string> values = vera::split(line,',');
        int resolution = 24;

        if (values.size() > 1)
            resolution  = vera::toInt(values[1]);
        vera::Mesh mesh = vera::sphereMesh(resolution);
        mesh.setDrawMode(vera::POINTS);

        sandbox.loadModel( new vera::Model("pcl_sphere", mesh) );

        #if defined(__EMSCRIPTEN__)
        // Commands are parse in the main GL loop in EMSCRIPTEN,
        // there is no risk to reload shaders outside main GL thread
        sandbox.resetShaders(files);
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        sandbox.getSceneRender().loadScene(sandbox.uniforms);
        #else
        // Initialize SceneRender commands before triggering reload
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        // Reloading shaders can't be done directly on multi-thread (event thread)
        // to solve that, we trigger reloading by flagging changes on all files
        // witch signal the main GL thread to reload assets
        for (size_t i = 0; i < files.size(); i++)
            files[i].lastChange = 0;
        #endif

        return true;
    }, "pcl_sphere[,<RESOLUTION>]", "add sphere mesh"));

    commands.push_back(Command("icosphere", [&](const std::string & line) {
        std::vector<std::string> values = vera::split(line,',');
        int resolution = 3;

        if (values.size() > 1)
            resolution  = vera::toInt(values[1]);
            
        sandbox.loadModel( new vera::Model("icosphere", vera::icosphereMesh(1.0, resolution) ) );

        #if defined(__EMSCRIPTEN__)
        // Commands are parse in the main GL loop in EMSCRIPTEN,
        // there is no risk to reload shaders outside main GL thread
        sandbox.resetShaders(files);
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        sandbox.getSceneRender().loadScene(sandbox.uniforms);
        #else
        // Initialize SceneRender commands before triggering reload
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        // Reloading shaders can't be done directly on multi-thread (event thread)
        // to solve that, we trigger reloading by flagging changes on all files
        // witch signal the main GL thread to reload assets
        for (size_t i = 0; i < files.size(); i++)
            files[i].lastChange = 0;
        #endif

        return true;
    }, "icosphere[,<RESOLUTION>]", "add icosphere mesh"));


    commands.push_back(Command("cylinder", [&](const std::string & line) {
        std::vector<std::string> values = vera::split(line,',');
        int resolutionR = 16;
        int resolutionH = 3;
        int resolutionC = 1;

        if (values.size() > 1) {
            resolutionR  = vera::toInt(values[1]);
        }
        if (values.size() > 2) {
            resolutionH  = vera::toInt(values[2]);
        }
        if (values.size() > 3) {
            resolutionC  = vera::toInt(values[3]);
        }
            
        sandbox.loadModel( new vera::Model("c", vera::cylinderMesh(1.0, 1.0, resolutionR, resolutionH, resolutionC, resolutionC != 0) ) );

        #if defined(__EMSCRIPTEN__)
        // Commands are parse in the main GL loop in EMSCRIPTEN,
        // there is no risk to reload shaders outside main GL thread
        sandbox.resetShaders(files);
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        sandbox.getSceneRender().loadScene(sandbox.uniforms);
        #else
        // Initialize SceneRender commands before triggering reload
        sandbox.getSceneRender().commandsInit(commands, sandbox.uniforms);
        sandbox.getSceneRender().uniformsInit(sandbox.uniforms);
        // Reloading shaders can't be done directly on multi-thread (event thread)
        // to solve that, we trigger reloading by flagging changes on all files
        // witch signal the main GL thread to reload assets
        for (size_t i = 0; i < files.size(); i++)
            files[i].lastChange = 0;
        #endif

        return true;
    }, "cylinder[,<RESOLUTION_RADIUS>,<RESOLUTION_HEIGHT>]]", "add cylinder mesh"));

    commands.push_back(Command("wait", [&](const std::string& _line){ 
        std::vector<std::string> values = vera::split(_line,',');
        if (values.size() == 2) {
            if (values[0] == "wait_sec")
                std::this_thread::sleep_for(std::chrono::seconds( vera::toInt(values[1])) );
            else if (values[0] == "wait_ms")
                std::this_thread::sleep_for(std::chrono::milliseconds( vera::toInt(values[1])) );
            else if (values[0] == "wait_us")
                std::this_thread::sleep_for(std::chrono::microseconds( vera::toInt(values[1])) );
            else
                std::this_thread::sleep_for(std::chrono::microseconds( (int)(vera::toFloat(values[1]) * 1000000) ));
            return true;
        }
        return false;
    },
    "wait,<seconds>", "wait for X <seconds> before excecuting another command", false, vera::COMMAND_BLOCKING));

    // ACTIONS commands
    //
    commands.push_back(Command("reload", [&](const std::string& _line){ 
        if (_line == "reload" || _line == "reload,all") {
            for (size_t i = 0; i < files.size(); i++) 
                sandbox.onFileChange( files, i );
            return true;
        }
        else {
            std::vector<std::string> values = vera::split(_line,',');
            if (values.size() == 2 && values[0] == "reload") {
                for (size_t i = 0; i < files.size(); i++) {
                    if (files[i].path == values[1]) {
                        sandbox.onFileChange( files, i );
                        return true;
                    } 
                }
            }
        }
        return false;
    },
    "reload[,<filename>]", "reload one or all files", false));

    commands.push_back(Command("update", [&](const std::string& _line){ 
        if (_line == "update") {
            vera::flagChange();
            return true;
        }
        return false;
    },
    "update", "force all uniforms to be updated", false));

    commands.push_back(Command("exit", [&](const std::string& _line){ 
        if (_line == "exit") {
            bTerminate = true;
            // bKeepRunnig.store(false);
            return true;
        }
        return false;
    },
    "exit", "close glslViewer", false, vera::COMMAND_EXIT));

    commands.push_back(Command("quit", [&](const std::string& _line){ 
        if (_line == "quit") {
            bTerminate = true;
            // bKeepRunnig.store(false);
            return true;
        }
        return false;
    },
    "quit", "close glslViewer", false, vera::COMMAND_EXIT));

    commands.push_back(Command("q", [&](const std::string& _line){ 
        if (_line == "q") {
            bTerminate = true;
            // bKeepRunnig.store(false);
            return true;
        }
        return false;
    },
    "q", "close glslViewer", false, vera::COMMAND_EXIT));
}

#ifndef __EMSCRIPTEN__

void printUsage(char * executableName) {
    std::cerr << about << "\n" << std::endl;
    std::cerr << "This is a flexible console-base OpenGL Sandbox to display 2D/3D GLSL shaders without the need of an UI. You can definitely make your own IDE or UI that communicates back/forth with glslViewer thought the standard POSIX console In/Out or OSC.\n" << std::endl;
    std::cerr << "For more information:"<< std::endl;
    std::cerr << "  - refer to repository wiki https://github.com/patriciogonzalezvivo/glslViewer/wiki"<< std::endl;
    std::cerr << "  - joing the #glslViewer channel in https://shader.zone/\n"<< std::endl;
    std::cerr << "Usage:"<< std::endl;
    std::cerr << "          " << executableName << " <frag_shader>.frag [<vert_shader>.vert <geometry>.obj|ply|stl|glb|gltf]\n" << std::endl;
    std::cerr << "Optional arguments:\n"<< std::endl;
    std::cerr << "      <texture>.(png/tga/jpg/bmp/psd/gif/exr/hdr/mov/mp4/rtsp/rtmp/etc)   # load and assign texture to uniform u_tex<N>" << std::endl;
    std::cerr << "      -<uniform_name> <texture>.(png/tga/jpg/bmp/psd/gif/exr/hdr)         # load a textures with a custom name" << std::endl;
    std::cerr << "      --video <video_device_number>   # open video device allocated wit that particular id" << std::endl;
    std::cerr << "      --audio [<capture_device_id>]   # open audio capture device as sampler2D texture " << std::endl;
    std::cerr << "      -C <enviromental_map>.(png/tga/jpg/bmp/psd/gif/hdr)     # load a env. map as cubemap" << std::endl;
    std::cerr << "      -c <enviromental_map>.(png/tga/jpg/bmp/psd/gif/hdr)     # load a env. map as cubemap but hided" << std::endl;
    std::cerr << "      -sh <enviromental_map>.(png/tga/jpg/bmp/psd/gif/hdr)    # load a env. map as spherical harmonics array" << std::endl;
    std::cerr << "      -vFlip                      # all textures after will be flipped vertically" << std::endl;
    std::cerr << "      -x <pixels>                 # set the X position of the window on the screen" << std::endl;
    std::cerr << "      -y <pixels>                 # set the Y position of the window on the screen" << std::endl;
    std::cerr << "      -s  or --size <pixels>      # set width and height of the window" << std::endl;
    std::cerr << "      -w  or --width <pixels>     # set the width of the window" << std::endl;
    std::cerr << "      -h  or --height <pixels>    # set the height of the window" << std::endl;
#if defined(DRIVER_GBM) 
    std::cerr << "      -d  or --display <display>  # open specific display port. Ex: -d /dev/dri/card1" << std::endl;
#endif
#if !defined(DRIVER_GLFW)
    std::cerr << "      -m  or --mouse <mouse>      # open specific mouse port. Ex: -d /dev/input/mice" << std::endl;
#endif
    std::cerr << "      -f  or --fullscreen         # load the window in fullscreen" << std::endl;
    std::cerr << "      -l  or --life-coding        # live code mode, where the billboard is allways visible" << std::endl;
    std::cerr << "      -ss or --screensaver        # screensaver mode, any pressed key will exit" << std::endl;
    std::cerr << "      --headless                  # headless rendering" << std::endl;
    std::cerr << "      --gpu <mode>                # GPU on hybrid-graphics machines: auto (default), discrete or integrated (also VERA_GPU=<mode>)" << std::endl;
    std::cerr << "      --nocursor                  # hide cursor" << std::endl;
    std::cerr << "      --nofloor                   # hide cursor" << std::endl;
    std::cerr << "      --noncurses                 # disable ncurses command interface" << std::endl;
    std::cerr << "      --mcp                       # serve the commands as an MCP (Model Context Protocol) server over stdin/stdout" << std::endl;
    std::cerr << "      --mcp-listen                # let agents reach this window through an MCP broker (vera-mcp or glslViewer --mcp-broker)" << std::endl;
    std::cerr << "      --mcp-broker                # no window: MCP server (stdin/stdout) to launch and drive glslViewer instances started with --mcp-listen" << std::endl;
    std::cerr << "      --mcp-id <id>               # unique id of this MCP session (default: $VERA_MCP_ID or a random one)" << std::endl;
    std::cerr << "      --fps <fps>                 # fix the max FPS" << std::endl;
    std::cerr << "      --time <seconds>            # freeze u_time to a fixed value (deterministic renders)" << std::endl;
    std::cerr << "      --fxaa                      # set FXAA as postprocess filter" << std::endl;
    std::cerr << "      --quilt <0-15>              # quilt render (HoloPlay)" << std::endl;
    std::cerr << "      --quilt_tile <N>            # render a particular tile of a quilt (HoloPlay)" << std::endl;
    std::cerr << "      --lenticular <visual.json>  # lenticular calibration file, Looking Glass Model (HoloPlay)" << std::endl;
    std::cerr << "      -I<include_folder>          # add an include folder to default for #include files" << std::endl;
    std::cerr << "      -D<define>                  # add system #defines directly from the console argument" << std::endl;
    std::cerr << "      -p <OSC_port>               # open OSC listening port" << std::endl;
    std::cerr << "      -e  or -E <command>         # execute command when start. Multiple -e commands can be stack" << std::endl;
    std::cerr << "      -v  or --version            # return glslViewer version" << std::endl;
    std::cerr << "      --verbose                   # turn verbose outputs on" << std::endl;
    std::cerr << "      --help                      # print help for one or all command" << std::endl;
}

void onExit() {

    #if defined(SUPPORT_LIBAV) && !defined(PLATFORM_RPI)
    recordingPipeClose();
    #endif

    // clear screen
    glClear( GL_COLOR_BUFFER_BIT );

    // Delete the dynamic resources. Scene::clear() frees models, textures,
    // cubemaps, shaders, etc. but NOT fonts -- if left to the global static
    // destructor they'd free their atlas GL texture AFTER closeGL() has
    // destroyed the context, which crashes. Free them here while it's alive.
    sandbox.uniforms.clearFonts();
    sandbox.uniforms.clear();

    // close openGL instance
    vera::closeGL();
}

//  Watching Thread
//============================================================================
void fileWatcherThread() {
    struct stat st;
    while ( bKeepRunnig.load() ) {
        // Hold the lock for the whole pass: `model,<name>,load,...` can append
        // to `files` from the console thread, which may reallocate it.
        filesMutex.lock();
        for (size_t i = 0; i < files.size(); i++) {
            // IMPORTANT: check stat()'s return value. On failure (e.g. a shader
            // #include dependency whose path can't be stat'd) `st` is left
            // untouched, retaining the PREVIOUS file's mtime -- which then reads
            // as a "change" on every poll, firing onFileChange()/resetShaders()
            // twice a second. That spurious reset calls console_clear(), which
            // wipes the command line being typed in the ncurses console. Skip
            // files we can't stat instead of acting on stale data.
            if ( stat( files[i].path.c_str(), &st ) != 0 )
                continue;

            int date = st.st_mtime;
            if ( date != files[i].lastChange ) {
                files[i].lastChange = date;
                sandbox.onFileChange( files, i );
            }
        }
        filesMutex.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds( 500 ));
    }
}

//  Command line Thread
//============================================================================
void cinWatcherThread() {

    #if defined(SUPPORT_NCURSES)
    if (commands_ncurses) {
        console_init(oscPort);
        signal(SIGWINCH, console_sigwinch_handler);
        console_refresh();
    }
    #endif

    while (!sandbox.isReady()) {
        vera::sleep_ms( vera::getRestSec() * 1000000 );
        std::this_thread::sleep_for(std::chrono::milliseconds( vera::getRestMs() ));
    }

    // Argument commands to execute comming from -e or -E
    if (commandsArgs.size() > 0) {
        for (size_t i = 0; i < commandsArgs.size(); i++) {
            commandsRun(commandsArgs[i]);
            #if defined(SUPPORT_NCURSES)
            console_refresh();
            #endif
        }
        commandsArgs.clear();

        // If it's using -E exit after executing all commands
        if (commandsExit) {
            bTerminate = true;
            // bKeepRunnig.store(false);
        }
    }

    // In MCP mode stdin belongs to the MCP server
    if (mcpMode)
        return;

    #if defined(SUPPORT_NCURSES)
    if (commands_ncurses) {
        while ( bKeepRunnig.load() ) {
            std::string cmd;
            if (console_getline(cmd, commands, sandbox))
                if (cmd.size() > 0)
                    commandsRun(cmd);
        }
        console_end();
    } else
    #endif
    {
        // Commands coming from the console IN
        std::string cmd;
        std::cout << "// > ";
        while (std::getline(std::cin, cmd)) {
            commandsRun(cmd);
            std::cout << "// > ";
        }
    }
}

#endif

#if !defined(__EMSCRIPTEN__)

//  MCP server
//============================================================================
static const char* fileTypeName(FileType _type) {
    switch (_type) {
        case FRAG_SHADER:       return "fragment";
        case VERT_SHADER:       return "vertex";
        case IMAGE:             return "image";
        case GEOMETRY:          return "geometry";
        case CUBEMAP:           return "cubemap";
        case GLSL_DEPENDENCY:   return "dependency";
        case IMAGE_BUMPMAP:     return "bumpmap";
    }
    return "unknown";
}

void mcpInit() {
    typedef vera::McpServer::Json Json;
    static vera::McpServer server("glslViewer", version);
    server.setInstanceId(mcpId);
    server.setInstructions(
        "glslViewer is a live GLSL shader sandbox. Every console command is available through "
        "run_command (one per line, comma separated arguments, ex: 'camera_position,0,0,5'); use "
        "list_commands and help to discover them. Running a command without arguments usually prints "
        "its current value. Use get_shader_errors after editing shader files (they hot reload), "
        "set_shader to try new code without touching files and capture_frame to see the result (also of a single render "
        "pass with 'buffer'). diff_frames compares images, benchmark measures render cost, capture_variants and "
        "capture_turntable return several views in one call.");

    server.addCommandTools(commands, commandsExecute);

    server.setInstanceInfo([](){
        Json info;
        Json list = Json::array();
        filesMutex.lock();
        for (size_t i = 0; i < files.size(); i++)
            list.push_back( Json{ {"path", files[i].path}, {"type", fileTypeName(files[i].type)} } );
        filesMutex.unlock();
        info["files"] = list;
        info["window"] = Json{ {"width", vera::getWindowWidth()}, {"height", vera::getWindowHeight()}, {"headless", vera::getWindowStyle() == vera::HEADLESS} };
        info["osc_port"] = oscPort;
        return info;
    });

    server.addTool("get_shader_errors",
        "Compilation state of every shader (main, buffers, passes, models, ...) with errors and warnings mapped to the original file and line. "
        "Set wait_for_compile to block until the next compilation (ex: right after editing a shader file).",
        Json{ {"type", "object"}, {"properties", {
            {"all", { {"type", "boolean"}, {"description", "include shaders without issues (default false)"} }},
            {"wait_for_compile", { {"type", "boolean"}, {"description", "wait for the next compilation before reporting (default false)"} }},
            {"timeout_ms", { {"type", "integer"}, {"description", "max time to wait for a compilation (default 5000)"} }}
        }} },
        [](const Json& _args) {
            if (_args.value("wait_for_compile", false))
                vera::waitForShaderCompile(vera::getShaderCompileCount(), _args.value("timeout_ms", 5000), 250);
            Json errors = sandbox.shaderErrors(_args.value("all", false));
            vera::McpServer::ToolResult rta(GlslViewer::shaderErrorsToString(errors));
            rta.structured = errors;
            return rta;
        }, true);

    server.addTool("set_shader",
        "Replace the fragment or vertex shader source in memory (files are not modified; editing the loaded file reloads it again). "
        "Waits for the compilation and returns the resulting errors.",
        Json{ {"type", "object"}, {"properties", {
            {"stage", { {"type", "string"}, {"enum", {"fragment", "vertex"}}, {"description", "shader stage (default fragment)"} }},
            {"source", { {"type", "string"}, {"description", "complete GLSL source; #include directives are resolved"} }},
            {"timeout_ms", { {"type", "integer"}, {"description", "max time to wait for the compilation (default 5000)"} }}
        }}, {"required", {"source"}} },
        [](const Json& _args) {
            std::string stage = _args.value("stage", "fragment");
            if (stage != "fragment" && stage != "vertex")
                return vera::McpServer::ToolResult("stage should be 'fragment' or 'vertex'", true);
            if (!_args.contains("source") || !_args["source"].is_string())
                return vera::McpServer::ToolResult("missing 'source'", true);

            uint64_t before = vera::getShaderCompileCount();
            commandsMutex.lock();
            // relative #includes resolve as if the source was the loaded file
            int index = stage == "fragment" ? sandbox.frag_index : sandbox.vert_index;
            std::string pwd = (index >= 0 && index < (int)files.size()) ? vera::getBaseDir(files[index].path) : "";
            sandbox.setSource(stage == "fragment" ? FRAGMENT : VERTEX, _args["source"].get<std::string>(), pwd);
            sandbox.resetShaders(files);
            commandsMutex.unlock();

            int timeout = _args.value("timeout_ms", 5000);
            bool compiled = vera::waitForShaderCompile(before, timeout, 250) != before;
            Json errors = sandbox.shaderErrors(false);
            errors["compiled"] = compiled;
            std::string text = compiled ? "" : "// no shader was compiled in " + vera::toString(timeout) + "ms\n";
            vera::McpServer::ToolResult rta(text + GlslViewer::shaderErrorsToString(errors));
            rta.structured = errors;
            return rta;
        });

    Json passProperty = { {"buffer", { {"type", "string"}, {"description", "render pass to capture instead of the final frame (ex: u_buffer0, u_doubleBuffer0, u_scene, u_sceneNormal, u_scenePosition; see buffers,list)"} }} };
    auto capture = [](const std::string& _path, const Json& _args) {
        std::string pass = _args.value("buffer", "");
        return commandsExecute("screenshot," + _path + (pass.empty() ? "" : "," + pass));
    };
    server.addCaptureFrameTool(capture, 10000, passProperty);
    server.addDiffFramesTool(capture, 10000, passProperty);

    server.addTool("benchmark",
        "Measure rendering cost: renders at full speed for duration_ms and returns frame time, CPU time and GPU time "
        "(when the driver supports it) in milliseconds, plus fps. frame_ms is capped by vsync, so compare cpu_ms and gpu_ms "
        "before and after an optimization.",
        Json{ {"type", "object"}, {"properties", {
            {"duration_ms", { {"type", "integer"}, {"description", "measuring time (default 2000, max 30000)"} }},
            {"warmup_ms", { {"type", "integer"}, {"description", "time to render before measuring (default 300)"} }}
        }} },
        [](const Json& _args) {
            int duration = (std::max)(100, (std::min)(30000, _args.value("duration_ms", 2000)));
            int warmup = (std::max)(0, (std::min)(10000, _args.value("warmup_ms", 300)));

            bool wasFullFps = bRunAtFullFps;
            bRunAtFullFps = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(warmup));
            frameStats.reset();
            std::this_thread::sleep_for(std::chrono::milliseconds(duration));
            Json report = frameStats.report();
            bRunAtFullFps = wasFullFps;

            report["window"] = Json{ {"width", vera::getWindowWidth()}, {"height", vera::getWindowHeight()} };
            vera::McpServer::ToolResult rta(FrameStats::toString(report) + (report.contains("gpu_ms") ? "" : "// gpu_ms is not available on this driver\n"));
            rta.structured = report;
            return rta;
        }, true);

    server.addTool("capture_variants",
        "Render several variations of the scene and return one image per variation, in one call. Each variant is a list of "
        "commands (ex: 'u_hue,0.3', 'define,SHADOWS,1', 'camera_position,0,2,5') run before capturing. Shader compilation errors "
        "of every variant are reported. Use it for parameter sweeps, A/B comparisons, define/compatibility checks and look-dev. "
        "State is NOT restored unless 'restore' is given.",
        Json{ {"type", "object"}, {"properties", {
            {"variants", { {"type", "array"}, {"description", "up to 16 variants"}, {"items", { {"type", "object"}, {"properties", {
                {"name", { {"type", "string"}, {"description", "label for the variant"} }},
                {"commands", { {"description", "command line(s): a string (several separated by new lines) or an array of strings"} }}
            }}, {"required", {"commands"}} }} }},
            {"restore", { {"description", "command line(s) run after the last capture to undo the variants"} }},
            {"buffer", passProperty["buffer"]},
            {"settle_ms", { {"type", "integer"}, {"description", "time to wait for a shader recompilation after a variant's commands (default 300)"} }}
        }}, {"required", {"variants"}} },
        [](const Json& _args) {
            if (!_args.contains("variants") || !_args["variants"].is_array() || _args["variants"].empty())
                return vera::McpServer::ToolResult("missing 'variants'", true);
            if (_args["variants"].size() > 16)
                return vera::McpServer::ToolResult("too many variants (max 16)", true);

            auto lines = [](const Json& _commands) {
                std::vector<std::string> rta;
                if (_commands.is_string())
                    rta = vera::split(_commands.get<std::string>(), '\n');
                else if (_commands.is_array())
                    for (size_t i = 0; i < _commands.size(); i++)
                        if (_commands[i].is_string())
                            rta.push_back(_commands[i].get<std::string>());
                return rta;
            };

            int settle = _args.value("settle_ms", 300);
            Json captureArgs = Json::object();
            if (_args.contains("buffer"))
                captureArgs["buffer"] = _args["buffer"];

            vera::McpServer::ToolResult rta;
            Json summary = Json::array();
            for (size_t i = 0; i < _args["variants"].size(); i++) {
                const Json& variant = _args["variants"][i];
                std::string name = variant.value("name", "variant " + vera::toString(i));
                std::string problems;

                uint64_t before = vera::getShaderCompileCount();
                for (const std::string& line : lines(variant.contains("commands") ? variant["commands"] : Json()))
                    if (!line.empty()) {
                        vera::CommandResult cmd = commandsExecute(line);
                        if (!cmd.ok())
                            problems += "  '" + line + "': " + (cmd.error.empty() ? cmd.statusString() : cmd.error) + "\n";
                    }
                vera::waitForShaderCompile(before, settle, 250);

                Json errors = sandbox.shaderErrors(false);
                if (errors.value("errors", 0) > 0)
                    problems += GlslViewer::shaderErrorsToString(errors);

                vera::McpServer::ToolResult shot = server.runTool("capture_frame", captureArgs);
                if (shot.isError)
                    problems += "  capture failed: " + shot.text + "\n";
                for (size_t j = 0; j < shot.images.size(); j++)
                    rta.images.push_back(shot.images[j]);

                rta.text += "[" + vera::toString(i) + "] " + name + (problems.empty() ? ": ok\n" : ":\n" + problems);
                summary.push_back( Json{ {"name", name}, {"ok", problems.empty()}, {"image", shot.isError ? -1 : (int)rta.images.size() - 1} } );
            }

            for (const std::string& line : lines(_args.contains("restore") ? _args["restore"] : Json()))
                if (!line.empty())
                    commandsExecute(line);

            rta.structured = Json{ {"variants", summary} };
            return rta;
        });

    server.addTool("capture_turntable",
        "Orbit the camera around its target (vertical axis) and return one image per step, then restore the camera. "
        "Useful to inspect models, normals and materials from every side.",
        Json{ {"type", "object"}, {"properties", {
            {"frames", { {"type", "integer"}, {"description", "number of views around the model (default 8, max 36)"} }},
            {"buffer", passProperty["buffer"]},
            {"settle_ms", { {"type", "integer"}, {"description", "time to wait between moving the camera and capturing (default 100)"} }}
        }} },
        [](const Json& _args) {
            int frames = (std::max)(1, (std::min)(36, _args.value("frames", 8)));
            int settle = (std::max)(0, _args.value("settle_ms", 100));

            auto readVec = [](const std::string& _command, glm::vec3& _v) {
                vera::CommandResult cmd = commandsExecute(_command);
                std::vector<std::string> values = vera::split(cmd.output, ',');
                if (!cmd.ok() || values.size() != 3)
                    return false;
                _v = glm::vec3(vera::toFloat(values[0]), vera::toFloat(values[1]), vera::toFloat(values[2]));
                return true;
            };

            glm::vec3 position, target;
            if (!readVec("camera_position", position) || !readVec("camera_look_at", target))
                return vera::McpServer::ToolResult("can't read the camera", true);

            Json captureArgs = Json::object();
            if (_args.contains("buffer"))
                captureArgs["buffer"] = _args["buffer"];

            glm::vec3 offset = position - target;
            vera::McpServer::ToolResult rta;
            for (int i = 0; i < frames; i++) {
                float a = 2.0f * 3.14159265f * (float)i / (float)frames;
                glm::vec3 p = target + glm::vec3(offset.x * cos(a) + offset.z * sin(a), offset.y, -offset.x * sin(a) + offset.z * cos(a));
                commandsExecute("camera_position," + vera::toString(p.x, 5) + "," + vera::toString(p.y, 5) + "," + vera::toString(p.z, 5));
                std::this_thread::sleep_for(std::chrono::milliseconds(settle));

                vera::McpServer::ToolResult shot = server.runTool("capture_frame", captureArgs);
                if (shot.isError) {
                    rta.text += "view " + vera::toString(i) + ": " + shot.text + "\n";
                    rta.isError = true;
                    break;
                }
                rta.images.push_back(shot.images[0]);
                rta.text += "view " + vera::toString(i) + ": " + vera::toString((int)(a * 180.0f / 3.14159265f)) + " deg\n";
            }

            commandsExecute("camera_position," + vera::toString(position.x, 5) + "," + vera::toString(position.y, 5) + "," + vera::toString(position.z, 5));
            return rta;
        });

    server.addResource("glslviewer://shader/fragment", "fragment shader", "Current fragment shader source with #includes resolved", "text/x-glsl",
        [](){ return sandbox.getSource(FRAGMENT); });
    server.addResource("glslviewer://shader/vertex", "vertex shader", "Current vertex shader source with #includes resolved", "text/x-glsl",
        [](){ return sandbox.getSource(VERTEX); });
    server.addResource("glslviewer://errors", "shader errors", "Compilation state of every shader", "application/json",
        [](){ return sandbox.shaderErrors(true).dump(2); });
    server.addResource("glslviewer://commands", "commands", "Every console command with its usage", "text/plain",
        [](){ return vera::commandsHelp(commands); });

    server.start(mcpMode, mcpListen, [](){ bTerminate = true; });
}

#endif
