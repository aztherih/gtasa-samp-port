// Android app-layer glue for SampNetwork.
//
// - JNI methods on GameActivity control the connection and send chat.
// - PortSampTick runs once per frame on the game thread (called from
//   osw_linux.cpp's MessageLoop), drains the SampNetwork event queue, and
//   calls PortSampGameSpawnPlayer on PlayerInit.
// - GameActivity polls nativeSampStatus/nativeSampTakeChat from its UI thread.
//   The network thread never touches game or UI state.

#include "SampNetwork.h"

#include "samp/proto/samp_key.hpp"

#include <android/log.h>
#include <jni.h>

#include <cstdio>
#include <deque>
#include <mutex>
#include <string>

extern "C" int PortSampGameSpawnPlayer(void);

namespace {

const char *kTag = "SampNet";
const size_t kMaxChatLines = 6;

std::mutex g_mutex;
std::string g_status = "Not connected";
std::deque<std::string> g_chatLines;
bool g_spawnPending = false;
bool g_spawnFailureLogged = false;

SampNetwork &net()
{
    static SampNetwork instance;
    return instance;
}

std::string jstring_to_string(JNIEnv *env, jstring value)
{
    if (!value)
        return std::string();
    const char *chars = env->GetStringUTFChars(value, nullptr);
    if (!chars)
        return std::string();
    std::string text(chars);
    env->ReleaseStringUTFChars(value, chars);
    return text;
}

void set_status_locked(const std::string &text)
{
    g_status = text;
}

void append_chat_locked(const std::string &text)
{
    if (text.empty())
        return;
    g_chatLines.push_back(text);
    while (g_chatLines.size() > kMaxChatLines)
        g_chatLines.pop_front();
}

}  // namespace

extern "C" void PortSampTick(void)
{
    SampNetwork &network = net();
    SampNetwork::Event event;

    while (network.drainEvent(event)) {
        bool spawn = false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            switch (event.type) {
            case SampNetwork::Event::Connected:
                set_status_locked("Connected");
                __android_log_print(ANDROID_LOG_INFO, kTag, "status: connected");
                break;
            case SampNetwork::Event::PlayerInit:
                set_status_locked("Connected (waiting for player)");
                g_spawnPending = true;
                g_spawnFailureLogged = false;
                __android_log_print(ANDROID_LOG_INFO, kTag,
                                    "status: PlayerInit received, waiting to spawn local player");
                spawn = true;
                break;
            case SampNetwork::Event::ServerChat:
                append_chat_locked(event.text);
                break;
            case SampNetwork::Event::ConnectionFailed:
                set_status_locked("Connection failed: " +
                                  (event.text.empty() ? std::string("rejected") : event.text));
                g_spawnPending = false;
                break;
            case SampNetwork::Event::Disconnected:
                set_status_locked("Disconnected");
                g_spawnPending = false;
                break;
            }
        }
        if (spawn)
            __android_log_print(ANDROID_LOG_INFO, kTag, "spawn requested on game thread");
    }

    bool pending = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        pending = g_spawnPending;
    }
    if (pending) {
        // Runs on the game thread, so touching the game state here is safe.
        if (PortSampGameSpawnPlayer()) {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_spawnPending = false;
            set_status_locked("Spawned");
            __android_log_print(ANDROID_LOG_INFO, kTag, "status: local player spawned");
        } else {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_spawnFailureLogged) {
                g_spawnFailureLogged = true;
                __android_log_print(ANDROID_LOG_INFO, kTag,
                                    "waiting for the local player to exist before spawning");
            }
        }
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_alyn_sampport_GameActivity_nativeSampConnect(JNIEnv *env, jclass clazz, jstring host,
                                                      jint port, jstring nickname)
{
    (void)clazz;
    std::string hostText = jstring_to_string(env, host);
    std::string nickText = jstring_to_string(env, nickname);
    if (hostText.empty() || port <= 0 || port > 65535 || nickText.empty()) {
        std::lock_guard<std::mutex> lock(g_mutex);
        set_status_locked("Connection failed: enter host, port and nickname");
        return;
    }

    SampNetwork &network = net();
    network.disconnect();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status = "Connecting to " + hostText + ":" + std::to_string(port);
        g_chatLines.clear();
        g_spawnPending = false;
        g_spawnFailureLogged = false;
    }
    std::string serial = samp::proto::key::generate("samp_clone", 1001);
    if (!network.connect(hostText, static_cast<std::uint16_t>(port), nickText, serial,
                         "0.3.DL-R1")) {
        std::lock_guard<std::mutex> lock(g_mutex);
        set_status_locked("Connection failed: could not start network thread");
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_alyn_sampport_GameActivity_nativeSampDisconnect(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    SampNetwork &network = net();
    bool wasRunning = network.isRunning();
    network.disconnect();
    if (wasRunning) {
        std::lock_guard<std::mutex> lock(g_mutex);
        set_status_locked("Disconnected");
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_alyn_sampport_GameActivity_nativeSampSendChat(JNIEnv *env, jclass clazz, jstring text)
{
    (void)clazz;
    std::string message = jstring_to_string(env, text);
    if (message.empty())
        return;
    if (!net().sendChat(message)) {
        __android_log_print(ANDROID_LOG_WARN, kTag, "chat not queued: network not running");
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_alyn_sampport_GameActivity_nativeSampStatus(JNIEnv *env, jclass clazz)
{
    (void)clazz;
    std::lock_guard<std::mutex> lock(g_mutex);
    return env->NewStringUTF(g_status.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_alyn_sampport_GameActivity_nativeSampTakeChat(JNIEnv *env, jclass clazz)
{
    (void)clazz;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_chatLines.empty())
        return nullptr;
    std::string line = g_chatLines.front();
    g_chatLines.pop_front();
    return env->NewStringUTF(line.c_str());
}
