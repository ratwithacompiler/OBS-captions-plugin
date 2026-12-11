#ifndef CAPTION_TEXT_RENDER_CORE_H
#define CAPTION_TEXT_RENDER_CORE_H

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "text_render_params.h"

struct TextBitmap {
    std::vector<uint8_t> pixels;
    uint32_t cx = 0;
    uint32_t cy = 0;
};

class TextRenderer {
public:
    virtual ~TextRenderer() = default;

    virtual bool render(uint64_t source_id, const TextRenderParams &params, TextBitmap &out) = 0;

    virtual void forget(uint64_t source_id) = 0;
};

// create/destroy/map/unmap are only called between enter() and leave()
class TextGpu {
public:
    virtual ~TextGpu() = default;

    virtual void enter() = 0;

    virtual void leave() = 0;

    virtual void *create(uint32_t cx, uint32_t cy) = 0;

    virtual void destroy(void *texture) = 0;

    virtual bool map(void *texture, uint8_t **data, uint32_t *linesize) = 0;

    virtual void unmap(void *texture) = 0;
};

struct TextTexture {
    void *texture = nullptr;
    uint32_t cap_cx = 0;
    uint32_t cap_cy = 0;
    uint32_t cx = 0;
    uint32_t cy = 0;
    uint32_t oversized_uploads = 0;
};

struct TextFront {
    void *texture = nullptr;
    uint32_t cx = 0;
    uint32_t cy = 0;
};

struct TextTextureSize {
    uint32_t cx = 0;
    uint32_t cy = 0;
};

TextTextureSize text_texture_wanted_size(uint32_t cx, uint32_t cy);

bool text_texture_oversized(uint32_t cap_cx, uint32_t cap_cy, TextTextureSize wanted);

TextTextureSize text_texture_grown_size(uint32_t cap_cx, uint32_t cap_cy, TextTextureSize wanted);

class TextRenderService;

class TextRenderSource {
public:
    uint32_t width() const { return cx.load(std::memory_order_relaxed); }

    uint32_t height() const { return cy.load(std::memory_order_relaxed); }

private:
    friend class TextRenderService;

    uint64_t id = 0;

    // guarded by TextRenderService::mutex
    bool removed = false;
    bool dirty = false;
    bool has_submitted = false;
    bool last_job_failed = false;
    TextRenderParams pending;
    TextRenderParams submitted;
    uint64_t served_round = 0;
    uint64_t last_cost_ns = 0;

    // back is used by the worker without state_mutex while back_ready is false
    std::mutex state_mutex;
    bool back_ready = false;
    bool front_valid = false;
    TextTexture front;
    TextTexture back;

    // worker only
    int create_level = 0;
    bool upload_failing = false;

    std::atomic<uint32_t> cx{0};
    std::atomic<uint32_t> cy{0};
};

class TextRenderService {
public:
    typedef std::function<std::unique_ptr<TextRenderer>()> RendererFactory;

    TextRenderService(std::shared_ptr<TextGpu> gpu, RendererFactory renderer_factory);

    ~TextRenderService();

    std::shared_ptr<TextRenderSource> add_source();

    void remove_source(const std::shared_ptr<TextRenderSource> &source);

    void submit(const std::shared_ptr<TextRenderSource> &source, const TextRenderParams &params);

    void tick(TextRenderSource &source);

    TextFront front(TextRenderSource &source);

    void device_lost();

    void device_rebuilt();

    void stop();

private:
    struct UploadStats {
        double lock_wait_ms = 0;
        double copy_ms = 0;
        bool created = false;
        bool uploaded = false;
    };

    void worker_loop();

    std::shared_ptr<TextRenderSource> pick_source();

    bool any_dirty() const;

    bool run_job(TextRenderSource &source, const TextRenderParams &params, TextRenderer &renderer,
                 TextBitmap &bitmap);

    void upload(TextRenderSource &source, const TextBitmap &bitmap, UploadStats &stats);

    void create_back_texture(TextRenderSource &source, uint32_t cx, uint32_t cy, bool shrink);

    std::shared_ptr<TextGpu> gpu;
    RendererFactory renderer_factory;

    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable job_done;
    std::vector<std::shared_ptr<TextRenderSource>> sources;
    std::vector<uint64_t> forgotten;
    TextRenderSource *current = nullptr;
    bool stopping = false;
    bool worker_started = false;
    uint64_t round = 1;
    uint64_t next_id = 1;
    std::thread worker;

    std::mutex copy_mutex;
    std::atomic<uint64_t> loss_epoch{0};
};

#endif //CAPTION_TEXT_RENDER_CORE_H
