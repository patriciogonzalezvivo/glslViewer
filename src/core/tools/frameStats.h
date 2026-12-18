#pragma once

#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <chrono>
#include <vector>
#include <string>
#include <algorithm>

#include "vera/gl/gl.h"
#include "json.hpp"

// GPU timer queries (GL 3.3, ARB/EXT_timer_query). The macOS headers only expose the EXT names.
#if defined(__APPLE__) && defined(GL_TIME_ELAPSED_EXT)
    #define FRAMESTATS_GPU
    #define FRAMESTATS_TIME_ELAPSED     GL_TIME_ELAPSED_EXT
    #define frameStatsQueryResult       glGetQueryObjectui64vEXT
    typedef GLuint64EXT                 FrameStatsNs;
#elif defined(GL_TIME_ELAPSED) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__) && !defined(PLATFORM_RPI) && !defined(DRIVER_DRM)
    #define FRAMESTATS_GPU
    #define FRAMESTATS_TIME_ELAPSED     GL_TIME_ELAPSED
    #define frameStatsQueryResult       glGetQueryObjectui64v
    typedef GLuint64                    FrameStatsNs;
#endif

#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821B
#define GL_MINOR_VERSION 0x821C
#endif

// Rolling statistics of the rendered frames: time between frames, CPU time spent
// rendering and, when the GL driver supports timer queries, GPU time.
// begin()/end() belong to the render thread; report()/reset() can be called from any thread.
class FrameStats {
public:
    FrameStats() : m_haveLast(false), m_gpuEnabled(false), m_gpuChecked(false), m_active(-1), m_next(0) {
        for (int i = 0; i < QUERIES; i++) {
            m_queries[i] = 0;
            m_pending[i] = false;
        }
    }

    void begin() {
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_haveLast)
                push(m_frame, ms(m_last, now));
            m_haveLast = true;
        }
        m_last = m_begin = now;
        gpuBegin();
    }

    void end() {
        gpuEnd();
        double cpu = ms(m_begin, std::chrono::steady_clock::now());
        std::lock_guard<std::mutex> lock(m_mutex);
        push(m_cpu, cpu);
    }

    void reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_frame.clear();
        m_cpu.clear();
        m_gpu.clear();
        m_haveLast = false;
    }

    nlohmann::json report() {
        std::lock_guard<std::mutex> lock(m_mutex);
        nlohmann::json rta;
        rta["frames"] = (int)m_cpu.size();
        rta["frame_ms"] = summary(m_frame);
        rta["cpu_ms"] = summary(m_cpu);
        if (m_gpuEnabled)
            rta["gpu_ms"] = summary(m_gpu);
        if (!m_frame.empty()) {
            double avg = 0.0;
            for (double v : m_frame) avg += v;
            avg /= m_frame.size();
            rta["fps"] = avg > 0.0 ? 1000.0 / avg : 0.0;
        }
        return rta;
    }

    static std::string toString(const nlohmann::json& _report) {
        std::string out = "frames," + std::to_string(_report.value("frames", 0)) + "\n";
        const char* keys[] = { "frame_ms", "cpu_ms", "gpu_ms" };
        for (size_t i = 0; i < 3; i++) {
            if (!_report.contains(keys[i]) || _report[keys[i]].empty())
                continue;
            const nlohmann::json& s = _report[keys[i]];
            out += std::string(keys[i]) + ",avg " + fmt(s["avg"]) + ",min " + fmt(s["min"]) + ",p95 " + fmt(s["p95"]) + ",max " + fmt(s["max"]) + "\n";
        }
        if (_report.contains("fps"))
            out += "fps," + fmt(_report["fps"]) + "\n";
        return out;
    }

private:
    static const size_t WINDOW = 240;
    static const int    QUERIES = 4;

    static double ms(std::chrono::steady_clock::time_point _a, std::chrono::steady_clock::time_point _b) {
        return std::chrono::duration<double, std::milli>(_b - _a).count();
    }

    static std::string fmt(const nlohmann::json& _v) {
        char buffer[32];
        snprintf(buffer, sizeof(buffer), "%.3f", _v.get<double>());
        return buffer;
    }

    static void push(std::deque<double>& _list, double _value) {
        _list.push_back(_value);
        while (_list.size() > WINDOW)
            _list.pop_front();
    }

    static nlohmann::json summary(const std::deque<double>& _list) {
        if (_list.empty())
            return nlohmann::json::object();
        std::vector<double> sorted(_list.begin(), _list.end());
        std::sort(sorted.begin(), sorted.end());
        double avg = 0.0;
        for (double v : sorted) avg += v;
        return { {"avg", avg / sorted.size()}, {"min", sorted.front()}, {"p95", sorted[(size_t)((sorted.size() - 1) * 0.95)]}, {"max", sorted.back()} };
    }

#if defined(FRAMESTATS_GPU)
    void gpuBegin() {
        if (!m_gpuChecked) {
            m_gpuChecked = true;
            GLint major = 0, minor = 0;
            glGetIntegerv(GL_MAJOR_VERSION, &major);
            glGetIntegerv(GL_MINOR_VERSION, &minor);
            glGetError();
            const char* extensions = (const char*)glGetString(GL_EXTENSIONS);   // legacy contexts
            if (major > 3 || (major == 3 && minor >= 3) || (extensions && strstr(extensions, "timer_query"))) {
                glGenQueries(QUERIES, m_queries);
                m_gpuEnabled = glGetError() == GL_NO_ERROR;
            }
        }
        if (!m_gpuEnabled)
            return;

        // collect what the GPU already finished
        for (int i = 0; i < QUERIES; i++) {
            GLint available = 0;
            if (!m_pending[i])
                continue;
            glGetQueryObjectiv(m_queries[i], GL_QUERY_RESULT_AVAILABLE, &available);
            if (available) {
                FrameStatsNs ns = 0;
                frameStatsQueryResult(m_queries[i], GL_QUERY_RESULT, &ns);
                m_pending[i] = false;
                std::lock_guard<std::mutex> lock(m_mutex);
                push(m_gpu, ns / 1.0e6);
            }
        }

        m_active = -1;
        for (int i = 0; i < QUERIES; i++) {
            int slot = (m_next + i) % QUERIES;
            if (!m_pending[slot]) {
                m_active = slot;
                m_next = (slot + 1) % QUERIES;
                glBeginQuery(FRAMESTATS_TIME_ELAPSED, m_queries[slot]);
                break;
            }
        }
    }

    void gpuEnd() {
        if (m_gpuEnabled && m_active >= 0) {
            glEndQuery(FRAMESTATS_TIME_ELAPSED);
            m_pending[m_active] = true;
            m_active = -1;
        }
    }
#else
    void gpuBegin() {}
    void gpuEnd() {}
#endif

    std::mutex          m_mutex;
    std::deque<double>  m_frame, m_cpu, m_gpu;
    std::chrono::steady_clock::time_point m_last, m_begin;
    bool                m_haveLast;
    std::atomic<bool>   m_gpuEnabled;
    bool                m_gpuChecked;

    GLuint              m_queries[QUERIES];
    bool                m_pending[QUERIES];
    int                 m_active;
    int                 m_next;
};
