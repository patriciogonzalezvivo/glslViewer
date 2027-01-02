#include "record.h"

#include <stdio.h>
#include <string.h>

#include <cstdio>
#include <atomic>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <mutex>

#include "vera/ops/fs.h"
#include "vera/ops/string.h"

#include "lockFreeQueue.h"
#include "console.h"

#if defined( _WIN32 )
#include <io.h>
#define P_CLOSE( file ) _pclose( file )
#define P_OPEN( cmd ) _popen( cmd, "wb" )  // write binary?
#else
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#define P_CLOSE( file ) pclose( file )
#define P_OPEN( cmd ) popen( cmd, "w" )
#endif

float fdelta = 0.04166666667f;
size_t counter = 0;

// PNG Sequence by secs
float sec_start = 0.0f;
float sec_head = 0.0f;
float sec_end = 0.0f;
bool  sec = false;

// PNG Sequence by frames
size_t frame_start = 0;
size_t frame_head = 0;
size_t frame_end = 0;
bool   frame = false;

#if defined(SUPPORT_LIBAV) && !defined(PLATFORM_RPI)

// Video by Seconds
using Clock         = std::chrono::steady_clock;
using TimePoint     = std::chrono::time_point<Clock>;
using Seconds       = std::chrono::duration<float>;

FILE*                       ffmpeg_pipe = nullptr;
std::atomic<bool>           pipe_isRecording;
std::thread                 pipe_thread;
RecordingSettings           pipe_settings;
std::atomic<bool>           pipe_failed{false};
std::mutex                  pipe_mutex;

TimePoint                   pipe_start;
TimePoint                   pipe_lastFrame;
LockFreeQueue               pipe_frames;

bool recordingPipe() { return pipe_isRecording.load(); }
bool recordingPipeFailed() { return pipe_failed.load(); }

static int pendingFrames() {
    std::lock_guard<std::mutex> lock(pipe_mutex);
    return pipe_frames.size();
}

static bool takeFrame(Pixels& pixels) {
    std::lock_guard<std::mutex> lock(pipe_mutex);
    return pipe_frames.consume(std::move(pixels));
}

static std::string quotePath(const std::string& path) {
#if defined(_WIN32)
    return "\"" + path + "\"";
#else
    std::string quoted = "'";
    for (char c : path)
        quoted += c == '\'' ? "'\\''" : std::string(1, c);
    return quoted + "'";
#endif
}

static void closePipe() {
    if (ffmpeg_pipe == nullptr)
        return;
    const int status = P_CLOSE(ffmpeg_pipe);
    ffmpeg_pipe = nullptr;
    if (status != 0) {
        pipe_failed = true;
        std::cerr << "FFmpeg exited unsuccessfully (status " << status << ")." << std::endl;
    }
    if (!pipe_failed.load())
        std::cout << "Finish saving " << pipe_settings.trg_path << std::endl;
    console_refresh();
}

void processFrame();

// From https://github.com/tyhenry/ofxFFmpeg
bool recordingPipeOpen(const RecordingSettings& _settings, float _start, float _end) {
    if (pipe_isRecording.load()) {
        std::cout << "Can't start recording - already started." << std::endl;
        return false;
    }

    if (pendingFrames() > 0) {
        std::cerr << "Can't start recording - previous recording is still processing." << std::endl;
        return false;
    }

    if (pipe_thread.joinable())
        pipe_thread.join();
    closePipe();
    pipe_failed = false;
    pipe_settings = _settings;
    if ( pipe_settings.trg_path.empty() ) {
        std::cerr << "Can't start recording - output path is not set!" << std::endl;
        return false;
    }

    std::string directory = vera::getBaseDir(pipe_settings.trg_path);
    if (directory.empty())
        directory = ".";
#if defined(_WIN32)
    const bool writable = _access(directory.c_str(), 2) == 0;
#else
    const bool writable = access(directory.c_str(), W_OK | X_OK) == 0;
#endif
    if (!writable || !vera::isFolder(directory) || vera::isFolder(pipe_settings.trg_path)) {
        std::cerr << "Can't start recording - output destination is not writable." << std::endl;
        return false;
    }
    const size_t limit = std::numeric_limits<size_t>::max();
    if (pipe_settings.src_width == 0 || pipe_settings.src_height == 0 ||
        pipe_settings.src_channels != 3 || pipe_settings.trg_width == 0 || pipe_settings.trg_height == 0 ||
        pipe_settings.src_width > limit / pipe_settings.src_height / pipe_settings.src_channels ||
        !std::isfinite(pipe_settings.src_fps) || pipe_settings.src_fps <= 0 ||
        !std::isfinite(pipe_settings.trg_fps) || pipe_settings.trg_fps <= 0 ||
        !std::isfinite(_start) || !std::isfinite(_end) || _end <= _start) {
        std::cerr << "Can't start recording - invalid dimensions, frame rate or time range." << std::endl;
        return false;
    }

    if (vera::urlExists(pipe_settings.trg_path)) {
        console_clear();
        std::cout << "That file " << pipe_settings.trg_path << " already exists.";

        int file_copy = 0;
        std::string extension = vera::getExt(pipe_settings.trg_path);
        std::string basename = pipe_settings.trg_path.substr(0,pipe_settings.trg_path.size() - extension.size() - 1 );
        while ( vera::urlExists(pipe_settings.trg_path) ) {
            pipe_settings.trg_path = basename + "_" + vera::toString(file_copy, 0, 3, '0') + '.' + extension;
            file_copy++;
        }

        std::cout << "Data will be save to " << pipe_settings.trg_path << " to avoid overwriting data." << std::endl;
        console_refresh();
    }

    if ( pipe_settings.ffmpegPath.empty() )
        pipe_settings.ffmpegPath = "ffmpeg";

    const std::string executable = quotePath(pipe_settings.ffmpegPath);
    if (std::system((executable + " -version > "
#if defined(_WIN32)
                     "NUL 2>&1"
#else
                     "/dev/null 2>&1"
#endif
                     ).c_str()) != 0) {
        std::cerr << "Can't start recording - FFmpeg is unavailable or failed to start." << std::endl;
        pipe_failed = true;
        return false;
    }

    fdelta = 1.0/pipe_settings.src_fps;
    counter = 0;

    sec_start = _start;
    sec_head = _start;
    sec_end = _end;

    std::string cmd = executable;
    std::vector<std::string> args = {
        "-y",   // overwrite
        "-an",                                                  // disable audio -- todo: add audio,`

        #if defined(SUPPORT_NCURSES)
        "-loglevel quiet",                                      // no log output
        // "-stats",                                            // only stats
        #endif

        // input
        "-r " + vera::toString( pipe_settings.src_fps ),         // input frame rate
        "-s " + std::to_string( pipe_settings.src_width ) +     // input resolution width
            "x" + std::to_string( pipe_settings.src_height ),   // input resolution height
        "-f rawvideo",                                          // input codec
        "-pix_fmt rgb24",                                       // input pixel format
        pipe_settings.src_args,                                 // custom input args
        "-i pipe:",                                             // input source (default pipe)

        pipe_settings.trg_args,                                 // custom output args
        quotePath(pipe_settings.trg_path)                       // output path
    };

    for ( size_t i = 0; i < args.size(); i++)
        if ( !args[i].empty() )
            cmd += " " + args[i];

    // std::cout << cmd << std::endl;

    ffmpeg_pipe = P_OPEN( cmd.c_str() );

    if ( !ffmpeg_pipe ) {
        // // get error string from 'errno' code
        // char errmsg[500];
        // std::strerror_s( errmsg, 500, errno );
        // std::cerr << "Unable to start recording. Error: " << errmsg << std::endl;

        std::cerr << "Unable to start recording." << std::endl;
        return false;
    }

    pipe_isRecording = true;
    try {
        pipe_thread = std::thread(&processFrame);
    }
    catch (const std::system_error& error) {
        pipe_isRecording = false;
        pipe_failed = true;
        closePipe();
        std::cerr << "Unable to start recording worker: " << error.what() << std::endl;
        return false;
    }
    return true;
}

void processFrame() {
#if !defined(_WIN32)
    // A failed encoder must not terminate the application on a pipe write.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &signals, nullptr);
#endif
    TimePoint lastFrameTime = Clock::now();
    while (pipe_isRecording.load() || pendingFrames() > 0) {
        Pixels pixels;
        if (!takeFrame(pixels) || !pixels) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        std::this_thread::sleep_until(lastFrameTime + Seconds(1.f / pipe_settings.src_fps));
        const size_t length = pipe_settings.src_width * pipe_settings.src_height * pipe_settings.src_channels;
        if (fwrite(pixels.get(), 1, length, ffmpeg_pipe) != length || fflush(ffmpeg_pipe) != 0) {
            pipe_failed = true;
            pipe_isRecording = false;
            std::cerr << "Unable to write the recording frame." << std::endl;
            break;
        }
        lastFrameTime = Clock::now();
    }
    closePipe();
}

size_t recordingPipeFrame( std::unique_ptr<unsigned char[]>&& _pixels ) {
    if ( !pipe_isRecording ) {
        std::cerr << "Can't add new frame - not in recording mode." << std::endl;
        return 0;
    }

    if ( counter == 0 ) {
        pipe_start      = Clock::now();
        pipe_lastFrame  = pipe_start;
    }

    {
        std::lock_guard<std::mutex> lock(pipe_mutex);
        pipe_frames.produce(std::move(_pixels));
    }
    pipe_lastFrame = Clock::now();

    size_t written              = 0;

    // // add new frame(s) at specified frame rate
    // float recordedDuration      = counter / pipe_settings.fps;
    // const float delta           = Seconds( Clock::now() - pipe_start ).count() - recordedDuration;
    // const size_t framesToWrite  = delta * pipe_settings.fps;
    // Pixels pixels;
    // // drop or duplicate frames to maintain constant framerate
    // while ( counter == 0 || framesToWrite > written ) {
    //     // copy pixel data
    //     if ( !pixPtr )
    //         pixPtr = new ofPixels( pixels );

    //     if ( written == framesToWrite - 1 )
    //         // only the last frame we produce owns the pixel data
    //         m_frames.produce( pixPtr );
    //     else {
    //         // otherwise, we reference the data
    //         ofPixels *pixRef = new ofPixels();
    //         pixRef->setFromExternalPixels( pixPtr->getData(), pixPtr->getWidth(), pixPtr->getHeight(), pixPtr->getPixelFormat() );  // re-use already copied pointer
    //         m_frames.produce( pixRef );
    //     }
    //     ++counter;
    //     ++written;
    //     pipe_lastFrame = Clock::now();
    // }

    return written;
}

void recordingPipeClose() {
    pipe_isRecording = false;
    frame = false;
    sec = false;

    if ( pipe_thread.joinable() )
        pipe_thread.join();

    closePipe();
    Pixels pixels;
    while (takeFrame(pixels))
        pixels.reset();
    counter = 0;
}

#else

bool    recordingPipe() { return false; };
#endif

// ---------------------------------------------------------------------------

void recordingStartSecs(float _start, float _end, float _fps) {
    fdelta = 1.0/_fps;
    counter = 0;

    sec_start = _start;
    sec_head = _start;
    sec_end = _end;
    sec = true;
}

void recordingStartFrames(int _start, int _end, float _fps) {
    fdelta = 1.0/_fps;
    counter = 0;

    frame_start = _start;
    frame_head = _start;
    frame_end = _end;
    frame = true;
}

void recordingFrameAdded() {
    counter++;

    if (sec) {
        sec_head += fdelta;
        if (sec_head >= sec_end)
            sec = false;
    }
    #if defined(SUPPORT_LIBAV) && !defined(PLATFORM_RPI)
    else if (recordingPipe()) {
        sec_head += fdelta;
        if (sec_head >= sec_end)
            pipe_isRecording = false;
    }
    #endif
    else if (frame) {
        frame_head++;
        if (frame_head >= frame_end)
            frame = false;
    }
}

bool isRecording() { return sec || frame || recordingPipe(); }

int getRecordingCount() { return counter; }
float getRecordingDelta() { return fdelta; }

float getRecordingPercentage() {
    if (sec || recordingPipe() )
        return ((sec_head - sec_start) / (sec_end - sec_start));
    else if (frame)
        return ( (float)(frame_head - frame_start) / (float)(frame_end - frame_start));
    else
        return 1.0;
}

int getRecordingFrame() {
    if (sec || recordingPipe() )
        return (int)(sec_start / fdelta) + counter;
    else
        return frame_head;

    return 0;
}

float getRecordingTime() {
    if (sec || recordingPipe() )
        return sec_head;
    else
        return frame_head * fdelta;
}
