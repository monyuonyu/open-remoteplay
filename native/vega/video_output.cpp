#include "video_output.h"

#include <apmf/apmf_base.h>
#include <apmf/data_object.h>
#include <apmf/process.h>
#include <apmf/ptr.h>

#include <apmf/iface/com/amazon/apmf/IMutableByteBufferMapping.h>
#include <apmf/iface/com/amazon/apmf/IProcess.h>
#include <apmf/iface/com/amazon/apmf/ISubscription.h>
#include <apmf/iface/com/amazon/kepler/buffer/IBuffer.h>
#include <apmf/iface/com/amazon/kepler/buffer/IBufferGroup.h>
#include <apmf/iface/com/amazon/kepler/buffer_queue/Frame.h>
#include <apmf/iface/com/amazon/kepler/buffer_queue/IBufferQueue.h>
#include <apmf/iface/com/amazon/kepler/buffer_queue/IBufferQueueModuleFactory.h>
#include <apmf/iface/com/amazon/kepler/buffer_queue/IBufferQueueReader.h>
#include <apmf/iface/com/amazon/kepler/buffer_queue/IBufferQueueReaderListener.h>
#include <apmf/iface/com/amazon/kepler/buffer_queue/IBufferQueueWriter.h>
#include <apmf/iface/com/amazon/kepler/buffer_queue/IBufferQueueWriterListener.h>
#include <apmf/iface/com/amazon/kepler/graphics/BufferMime.h>
#include <apmf/iface/com/amazon/kepler/graphics/BufferPixelFormat.h>
#include <apmf/iface/com/amazon/kepler/graphics/BufferUsage.h>
#include <apmf/iface/com/amazon/kepler/graphics/IBufferReleaseListener.h>
#include <apmf/iface/com/amazon/kepler/graphics/HdrMode.h>
#include <apmf/iface/com/amazon/kepler/graphics/HdrType.h>
#include <apmf/iface/com/amazon/kepler/graphics/IDisplay.h>
#include <apmf/iface/com/amazon/kepler/graphics/IDisplayConfig.h>
#include <apmf/iface/com/amazon/kepler/graphics/IDisplayController.h>
#include <apmf/iface/com/amazon/kepler/graphics/IDisplayManager.h>
#include <apmf/iface/com/amazon/kepler/graphics/IGraphicsModule.h>
#include <apmf/iface/com/amazon/kepler/graphics/IMediaSurface.h>
#include <apmf/iface/com/amazon/kepler/graphics/LlmState.h>
#include <apmf/iface/com/amazon/kepler/graphics/PresentResult.h>
#include <apmf/iface/com/amazon/kepler/media_descriptor/CodecMimeType.h>
#include <apmf/iface/com/amazon/kepler/media_descriptor/IMediaConfig.h>
#include <apmf/iface/com/amazon/kepler/media_descriptor/IMediaDescriptorFactory.h>
#include <apmf/iface/com/amazon/kepler/media_descriptor/IMediaFormat.h>
#include <apmf/iface/com/amazon/kepler/media_descriptor/IVideoDecoderFeatures.h>
#include <apmf/iface/com/amazon/kepler/media_descriptor/IVideoFormat.h>
#include <apmf/iface/com/amazon/kepler/media_descriptor/Resolution.h>
#include <apmf/iface/com/amazon/kepler/media_transform/IMediaFactory.h>
#include <apmf/iface/com/amazon/kepler/media_transform/IMediaTransform.h>
#include <apmf/iface/com/amazon/kepler/media_transform/IMediaTransformListener.h>
#include <apmf/iface/com/amazon/kepler/media_transform/MediaFrameMetadata.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "log.h"

namespace rp {
namespace {

namespace base = apmf::iface::com::amazon::apmf;
namespace buffer = apmf::iface::com::amazon::kepler::buffer;
namespace queue = apmf::iface::com::amazon::kepler::buffer_queue;
namespace graphics = apmf::iface::com::amazon::kepler::graphics;
namespace media = apmf::iface::com::amazon::kepler::media_descriptor;
namespace transform = apmf::iface::com::amazon::kepler::media_transform;

using Clock = std::chrono::steady_clock;
using std::chrono::microseconds;
using std::chrono::milliseconds;

constexpr size_t kInputBuffers = 4;
constexpr auto kInputPatience = milliseconds(12);

// Wakes a thread; a wake-up that comes early isn't missed.
class Bell {
public:
    void ring() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            rung_ = true;
        }
        condition_.notify_one();
    }
    void waitUntil(Clock::time_point deadline) {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait_until(lock, deadline, [this] { return rung_; });
        rung_ = false;
    }

private:
    std::mutex mutex_;
    std::condition_variable condition_;
    bool rung_ = false;
};

template <typename T>
apmf::Ptr<T> component(const char* name) {
    return apmf::GetProcessObject()->getComponent(name).template QueryInterface<T>();
}

}  // namespace

struct VideoOutput::Pipeline {
    apmf::Ptr<graphics::IDisplayController> controller;
    apmf::Ptr<graphics::IMediaSurface> surface;
    apmf::Ptr<graphics::IBufferReleaseListener> releases;  // the display doesn't keep it alive
    apmf::Ptr<base::ISubscription> releaseSubscription;
    apmf::Ptr<queue::IBufferQueue> input;
    apmf::Ptr<queue::IBufferQueueWriterListener> inputListener;
    apmf::Ptr<queue::IBufferQueueWriter> writer;
    apmf::Ptr<transform::IMediaTransformListener> decoderListener;
    apmf::Ptr<transform::IMediaTransform> decoder;
    apmf::Ptr<queue::IBufferQueueReaderListener> outputListener;
    apmf::Ptr<queue::IBufferQueueReader> reader;
    std::shared_ptr<Bell> inputBell = std::make_shared<Bell>();
    std::shared_ptr<Bell> outputBell = std::make_shared<Bell>();
    std::vector<queue::Frame> spare;  // input slots taken but not used

    std::mutex mutex;
    std::unordered_map<int64_t, queue::Frame> onScreen;  // by buffer
    std::map<uint64_t, Clock::time_point> decoding;      // by presentation time
    VideoTimes times;
    double decodeSum = 0, totalSum = 0;
    unsigned decoded = 0;
    bool shownAny = false;
    uint64_t lastTime = 0;

    std::atomic<bool> running{true};
    std::thread thread;

    void giveBack(queue::Frame& frame) {
        try {
            reader->enqueueFrame(frame);
        } catch (const std::exception&) {  // the decoder has stopped
        }
    }

    void show(queue::Frame frame, uint64_t time) {
        const auto id = frame.bufferGroup->getUniqueId();
        const auto group = frame.bufferGroup;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            onScreen[id] = std::move(frame);
        }
        bool accepted = false;
        try {
            // Without a time: at the next refresh.
            const auto r = surface->presentBuffer(group, nullptr, nullptr, 0, 0);
            accepted = r.value == graphics::PresentResult::SUBMITTED.value ||
                       r.value == graphics::PresentResult::QUEUED.value;
        } catch (const std::exception& e) {
            log(std::string("present: ") + e.what());
        }
        const auto now = Clock::now();
        const std::lock_guard<std::mutex> lock(mutex);
        if (accepted) {
            ++times.shown;
            if (!std::exchange(shownAny, true)) log("first picture on screen");
            const double ms = double(std::chrono::duration_cast<microseconds>(
                                         now.time_since_epoch()).count() - int64_t(time)) / 1000;
            totalSum += ms;
            times.totalMsMax = std::max(times.totalMsMax, ms);
            return;
        }
        // The display won't tell about a picture it never took.
        const auto it = onScreen.find(id);
        if (it == onScreen.end()) return;
        giveBack(it->second);
        onScreen.erase(it);
        ++times.skipped;
    }

    void outputLoop() {
        nameThread("rp-video");
        while (running) {
            queue::Frame newest;
            uint64_t newestTime = 0;
            for (;;) {
                queue::Frame frame;
                queue::DequeueStatus status = queue::DequeueStatus::QUEUE_CLOSED;
                try {
                    status = reader->tryDequeueFrame(&frame);
                } catch (const std::exception& e) {
                    log(std::string("decoder output: ") + e.what());
                }
                if (status == queue::DequeueStatus::QUEUE_CLOSED) return;
                if (status != queue::DequeueStatus::FRAME_OK || !frame.bufferGroup) break;
                uint64_t time = 0;
                if (frame.metaData)
                    if (const auto m = frame.metaData.TryQueryInterface<transform::MediaFrameMetadata>())
                        time = m->presentationTimeUs();
                {
                    const std::lock_guard<std::mutex> lock(mutex);
                    if (const auto it = decoding.find(time); it != decoding.end()) {
                        const double ms = double(std::chrono::duration_cast<microseconds>(
                                                     Clock::now() - it->second).count()) / 1000;
                        ++decoded;
                        decodeSum += ms;
                        times.decodeMsMax = std::max(times.decodeMsMax, ms);
                        decoding.erase(decoding.begin(), std::next(it));
                    }
                }
                // Only the newest picture matters. Showing them all would put
                // everything after a hiccup behind for good.
                if (newest.bufferGroup) {
                    giveBack(newest);
                    const std::lock_guard<std::mutex> lock(mutex);
                    ++times.skipped;
                }
                newest = std::move(frame);
                newestTime = time;
            }
            if (newest.bufferGroup) show(std::move(newest), newestTime);
            outputBell->waitUntil(Clock::now() + milliseconds(100));
        }
    }
};

namespace {

struct Releases : apmf::ApmfBase<Releases, graphics::IBufferReleaseListener> {
    explicit Releases(std::weak_ptr<VideoOutput::Pipeline> p) : pipeline(std::move(p)) {}
    void onBufferRelease(apmf::View<buffer::IBufferGroup> const group) {
        const auto p = pipeline.lock();
        if (!p || !group) return;
        const std::lock_guard<std::mutex> lock(p->mutex);
        const auto it = p->onScreen.find(group->getUniqueId());
        if (it == p->onScreen.end()) return;
        p->giveBack(it->second);
        p->onScreen.erase(it);
    }
    std::weak_ptr<VideoOutput::Pipeline> pipeline;
};

struct InputListener : apmf::ApmfBase<InputListener, queue::IBufferQueueWriterListener> {
    explicit InputListener(std::shared_ptr<Bell> b) : bell(std::move(b)) {}
    void onFrameAvailable() { bell->ring(); }
    void onInFlightFramesReclaimed() {}
    std::shared_ptr<Bell> bell;
};

struct OutputListener : apmf::ApmfBase<OutputListener, queue::IBufferQueueReaderListener> {
    explicit OutputListener(std::shared_ptr<Bell> b) : bell(std::move(b)) {}
    void onFrameAvailable() { bell->ring(); }
    void onWriterQueueDestroyed() { bell->ring(); }
    std::shared_ptr<Bell> bell;
};

// The decoder crashes if it's given none.
struct DecoderListener : apmf::ApmfBase<DecoderListener, transform::IMediaTransformListener> {
    void onStart() {}
    void onStop() {}
    void onFlush() {}
};

std::vector<apmf::Ptr<buffer::IBufferGroup>> inputBuffers(
    const apmf::Ptr<graphics::IGraphicsModule>& module, bool hevc, int width, int height) {
    const auto usage = apmf::MakeBuilderFor<graphics::BufferUsage>()
                           ->scanOut(false)->gpuWrite(false)->gpuRead(false)->cameraWrite(false)
                           ->cameraRead(false)->secured(false)->softwareReadOften(false)
                           ->softwareReadRarely(false)->softwareWriteOften(true)
                           ->softwareWriteRarely(false)->hardwareVideoDecoder(true)
                           ->hardwareVideoEncoder(false)->decrypt(false)->build()
                           .QueryInterface<graphics::BufferUsage>();
    const auto mime = hevc ? graphics::BufferMime::HEVC : graphics::BufferMime::H264;
    std::string error;
    for (const auto& format : {graphics::BufferPixelFormat::YUYV, graphics::BufferPixelFormat::NV12,
                               graphics::BufferPixelFormat::FLEX_YCbCr_420_888}) {
        std::vector<apmf::Ptr<buffer::IBufferGroup>> out;
        try {
            while (out.size() < kInputBuffers)
                out.push_back(module->createGraphicsBuffer(width, height, format, mime, usage));
            return out;
        } catch (const std::exception& e) {
            error = e.what();
        }
    }
    throw std::runtime_error("no input buffers: " + error);
}

// Says what the TV can do. Its game mode is left as it was: turned on, the
// decoder fell to 10 pictures a second soon after (seen once, 2026-12-30).
void prepareDisplay(const apmf::Ptr<graphics::IDisplayController>& controller) {
    try {
        const auto display = controller->getPrimaryDisplay();
        const auto config = display->getCurrentConfig();
        std::string text = "display " + std::to_string(config->getNativeWidthInPixels()) + "x" +
                           std::to_string(config->getNativeHeightInPixels()) + " at " +
                           std::to_string(display->getCurrentRefreshRateInMillihertz()) + " mHz, HDR types";
        for (const auto& t : config->getSupportedHdrType()) text += " " + std::to_string(t.value);
        const bool gameMode = display->isLowLatencyModeSupported();
        text += gameMode ? ", has a game mode" : ", no game mode";
        text += ", state " + std::to_string(display->getLowLatencyModeState().value);
        log(text);
        if (!gameMode) return;
        if (const auto manager = display.TryQueryInterface<graphics::IDisplayManager>()) {
            manager->setLowLatencyModeState(graphics::LlmState::LLM_AUTO);
        }
    } catch (const std::exception& e) {
        log(std::string("display: ") + e.what());
    }
}

}  // namespace

VideoOutput::VideoOutput(int64_t window, Codec codec, unsigned width, unsigned height, unsigned fps)
    : pipeline_(std::make_shared<Pipeline>()) {
    const bool hevc = codec == Codec::Hevc;
    const int w = static_cast<int>(width), h = static_cast<int>(height);
    auto& p = *pipeline_;
    const auto module = component<graphics::IGraphicsModule>("/com.amazon.kepler.graphics");
    p.controller = module->createDisplayControllerForSystemClients(nullptr);
    prepareDisplay(p.controller);
    p.surface = module->createMediaSurface(p.controller, window);
    p.releases = apmf::Ptr<Releases>::Make(std::weak_ptr<Pipeline>(pipeline_));
    p.releaseSubscription = p.surface->addBufferReleaseListener(p.releases);

    const auto queues = component<queue::IBufferQueueModuleFactory>("/com.amazon.kepler.buffer_queue");
    base::Uuid password{};
    p.input = queues->createBufferQueue(&password);
    p.inputListener = apmf::Ptr<InputListener>::Make(p.inputBell);
    p.writer = p.input->attachAsWriter(password, p.inputListener);

    const auto descriptors =
        component<media::IMediaDescriptorFactory>("/com.amazon.kepler.media_descriptor");
    const auto config = descriptors->createMediaConfigForVideoDecoder();
    config.QueryInterface<media::IMediaFormat>()->setMime(hevc ? media::CodecMimeType::MIME_HEVC
                                                               : media::CodecMimeType::MIME_H264);
    const auto format = config.QueryInterface<media::IVideoFormat>();
    format->setResolution(media::Resolution{w, h});
    format->setFrameRate(static_cast<float>(fps));
    try {
        config.QueryInterface<media::IVideoDecoderFeatures>()->requiresLowLatency();
    } catch (const std::exception& e) {
        log(std::string("no low-latency decoding: ") + e.what());
    }
    p.decoderListener = apmf::Ptr<DecoderListener>::Make();
    p.decoder = component<transform::IMediaFactory>("/com.amazon.kepler.media_transform")
                    ->createTransform(config, p.decoderListener, p.input);
    const auto buffers = inputBuffers(module, hevc, w, h);
    p.writer->addBuffers(apmf::detail::ArrayView<apmf::Ptr<buffer::IBufferGroup> const>(
        buffers.data(), buffers.size()));
    p.outputListener = apmf::Ptr<OutputListener>::Make(p.outputBell);
    p.reader = p.decoder->getOutputBufferQueue()->attachAsReader(p.outputListener);
    p.decoder->startAsync();
    p.thread = std::thread([raw = pipeline_.get()] { raw->outputLoop(); });
    log("video decoder started");
}

VideoOutput::~VideoOutput() {
    auto& p = *pipeline_;
    p.running = false;
    p.outputBell->ring();
    if (p.thread.joinable()) p.thread.join();
    for (const auto& step : {+[](Pipeline& q) { q.decoder->stopAsync(); },
                             +[](Pipeline& q) { q.decoder->flushAsync(); },
                             +[](Pipeline& q) { q.releaseSubscription->unsubscribe(); }}) {
        try {
            step(p);
        } catch (const std::exception& e) {
            log(std::string("stopping video: ") + e.what());
        }
    }
}

bool VideoOutput::submit(const VideoFrame& in) {
    auto& p = *pipeline_;
    queue::Frame frame;
    if (!p.spare.empty()) {
        frame = std::move(p.spare.back());
        p.spare.pop_back();
    }
    const auto deadline = Clock::now() + kInputPatience;
    while (!frame.bufferGroup) {
        const auto status = p.writer->tryDequeueFrame(&frame);
        if (status == queue::DequeueStatus::FRAME_OK && frame.bufferGroup) break;
        if (status == queue::DequeueStatus::QUEUE_CLOSED || Clock::now() >= deadline) {
            const std::lock_guard<std::mutex> lock(p.mutex);
            if (++p.times.dropped == 1) log("the decoder is busy; dropped a frame");
            return false;
        }
        p.inputBell->waitUntil(deadline);
    }

    const size_t headers = in.keyframe ? headers_.size() : 0;
    const size_t size = headers + in.size;
    try {
        const auto planes = frame.bufferGroup->getBuffers();
        if (planes.size() == 0 || static_cast<int64_t>(size) > planes[0]->getSize())
            throw std::runtime_error("frame of " + std::to_string(size) + " bytes doesn't fit");
        const auto mapping = planes[0]->mapForWriteOnly();
        auto* const to = reinterpret_cast<uint8_t*>(
            static_cast<uintptr_t>(mapping->getMapPointer().pointer));
        if (to) {
            std::memcpy(to, headers_.data(), headers);
            std::memcpy(to + headers, in.data, in.size);
        }
        mapping->close();
        if (!to) throw std::runtime_error("input buffer isn't mapped");
    } catch (const std::exception& e) {
        log(std::string("video input: ") + e.what());
        p.spare.push_back(std::move(frame));
        return false;
    }

    // Frames are named by when they began to arrive, which also times them.
    const auto arrived = static_cast<uint64_t>(
        std::chrono::duration_cast<microseconds>(in.firstPacket.time_since_epoch()).count());
    const uint64_t time = p.lastTime = std::max(p.lastTime + 1, arrived);
    frame.metaData = apmf::MakeBuilderFor<transform::MediaFrameMetadata>()
                         ->presentationTimeUs(time)
                         ->length(static_cast<int32_t>(size))
                         ->isSyncFrame(in.keyframe)
                         ->hasCodecConfig(headers > 0)
                         ->hasFormatChanged(false)
                         ->isLastFrame(false)
                         ->build();
    {
        const std::lock_guard<std::mutex> lock(p.mutex);
        p.decoding[time] = Clock::now();
        if (p.decoding.size() > 60) p.decoding.erase(p.decoding.begin());
    }
    p.writer->enqueueFrame(frame);
    return true;
}

VideoTimes VideoOutput::takeTimes() {
    auto& p = *pipeline_;
    const std::lock_guard<std::mutex> lock(p.mutex);
    auto t = p.times;
    if (p.decoded) t.decodeMs = p.decodeSum / p.decoded;
    if (t.shown) t.totalMs = p.totalSum / t.shown;
    p.times = {};
    p.decodeSum = p.totalSum = 0;
    p.decoded = 0;
    return t;
}

}  // namespace rp
