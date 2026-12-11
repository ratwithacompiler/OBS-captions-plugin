#include "text_render_core.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#include "log.h"

static const uint32_t TEXTURE_SIZE_STEP = 256;
static const uint32_t TEXTURE_MAX_SIZE = 16384;
static const uint64_t TEXTURE_KEEP_AREA = 1024ULL * 1024ULL;
static const uint64_t TEXTURE_MAX_GROWN_AREA = 20ULL * 1024ULL * 1024ULL;
static const uint32_t SHRINK_AFTER_OVERSIZED_UPLOADS = 128;

typedef std::chrono::steady_clock render_clock;

static double elapsed_ms(render_clock::time_point from, render_clock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}

static uint32_t round_up_size(uint64_t value) {
    const uint64_t rounded = (value + TEXTURE_SIZE_STEP - 1) / TEXTURE_SIZE_STEP * TEXTURE_SIZE_STEP;
    return (uint32_t) std::min<uint64_t>(rounded, TEXTURE_MAX_SIZE);
}

// one more row and column than the bitmap, for the copied edge pixels
TextTextureSize text_texture_wanted_size(uint32_t cx, uint32_t cy) {
    TextTextureSize size;
    size.cx = round_up_size((uint64_t) cx + 1);
    size.cy = round_up_size((uint64_t) cy + 1);
    return size;
}

bool text_texture_oversized(uint32_t cap_cx, uint32_t cap_cy, TextTextureSize wanted) {
    const uint64_t cap_area = (uint64_t) cap_cx * cap_cy;
    const uint64_t wanted_area = (uint64_t) wanted.cx * wanted.cy;
    return cap_area > TEXTURE_KEEP_AREA && cap_area > wanted_area * 4;
}

static uint32_t grown_dimension(uint32_t cap, uint32_t wanted) {
    if (cap >= wanted)
        return cap;

    return std::max(wanted, round_up_size((uint64_t) cap + cap / 2));
}

TextTextureSize text_texture_grown_size(uint32_t cap_cx, uint32_t cap_cy, TextTextureSize wanted) {
    TextTextureSize grown;
    grown.cx = grown_dimension(cap_cx, wanted.cx);
    grown.cy = grown_dimension(cap_cy, wanted.cy);

    if ((uint64_t) grown.cx * grown.cy > TEXTURE_MAX_GROWN_AREA || text_texture_oversized(grown.cx, grown.cy, wanted))
        return wanted;

    return grown;
}

TextRenderService::TextRenderService(std::shared_ptr<TextGpu> gpu, RendererFactory renderer_factory)
        : gpu(std::move(gpu)), renderer_factory(std::move(renderer_factory)) {
}

TextRenderService::~TextRenderService() {
    stop();
}

std::shared_ptr<TextRenderSource> TextRenderService::add_source() {
    auto source = std::make_shared<TextRenderSource>();

    std::lock_guard<std::mutex> lock(mutex);
    if (!stopping && !worker_started) {
        worker = std::thread([this]() { worker_loop(); });
        worker_started = true;
    }

    source->id = next_id++;
    sources.push_back(source);
    return source;
}

void TextRenderService::remove_source(const std::shared_ptr<TextRenderSource> &source) {
    if (!source)
        return;

    {
        std::unique_lock<std::mutex> lock(mutex);
        source->removed = true;
        source->dirty = false;
        sources.erase(std::remove(sources.begin(), sources.end(), source), sources.end());

        job_done.wait(lock, [&]() { return current != source.get(); });

        if (!stopping) {
            forgotten.push_back(source->id);
            wake.notify_one();
        }
    }

    gpu->enter();
    {
        std::lock_guard<std::mutex> lock(source->state_mutex);
        if (source->front.texture)
            gpu->destroy(source->front.texture);
        if (source->back.texture)
            gpu->destroy(source->back.texture);

        source->front = TextTexture();
        source->back = TextTexture();
        source->back_ready = false;
        source->front_valid = false;
    }
    gpu->leave();
}

void TextRenderService::submit(const std::shared_ptr<TextRenderSource> &source, const TextRenderParams &params) {
    if (!source)
        return;

    std::lock_guard<std::mutex> lock(mutex);
    if (stopping || source->removed)
        return;

    if (source->has_submitted && source->submitted == params && !source->last_job_failed)
        return;

    source->submitted = params;
    source->has_submitted = true;
    source->last_job_failed = false;
    source->pending = params;
    source->dirty = true;
    wake.notify_one();
}

void TextRenderService::tick(TextRenderSource &source) {
    std::lock_guard<std::mutex> lock(source.state_mutex);
    if (!source.back_ready)
        return;

    std::swap(source.front, source.back);
    source.back_ready = false;
    source.front_valid = true;
    source.cx.store(source.front.cx, std::memory_order_relaxed);
    source.cy.store(source.front.cy, std::memory_order_relaxed);
}

TextFront TextRenderService::front(TextRenderSource &source) {
    TextFront front;

    std::lock_guard<std::mutex> lock(source.state_mutex);
    if (source.front_valid && source.front.texture) {
        front.texture = source.front.texture;
        front.cx = source.front.cx;
        front.cy = source.front.cy;
    }
    return front;
}

void TextRenderService::device_lost() {
    std::lock_guard<std::mutex> lock(copy_mutex);
    loss_epoch.fetch_add(1);
}

void TextRenderService::device_rebuilt() {
    std::lock_guard<std::mutex> lock(mutex);
    for (auto &source: sources) {
        {
            std::lock_guard<std::mutex> state_lock(source->state_mutex);
            source->back_ready = false;
            source->front_valid = false;
        }

        if (source->has_submitted) {
            source->pending = source->submitted;
            source->dirty = true;
        }
    }
    wake.notify_one();
}

void TextRenderService::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (stopping)
            return;

        stopping = true;
        for (auto &source: sources)
            source->dirty = false;
    }
    wake.notify_all();

    if (worker.joinable())
        worker.join();
}

bool TextRenderService::any_dirty() const {
    for (auto &source: sources)
        if (source->dirty)
            return true;

    return false;
}

std::shared_ptr<TextRenderSource> TextRenderService::pick_source() {
    for (int pass = 0; pass < 2; pass++) {
        std::shared_ptr<TextRenderSource> best;
        for (auto &source: sources) {
            if (!source->dirty || source->served_round == round)
                continue;

            if (!best || source->last_cost_ns < best->last_cost_ns)
                best = source;
        }

        if (best) {
            best->served_round = round;
            return best;
        }
        round++;
    }
    return nullptr;
}

void TextRenderService::worker_loop() {
    std::unique_ptr<TextRenderer> renderer;
    try {
        renderer = renderer_factory();
    } catch (...) {
    }

    if (!renderer)
        error_log("caption text source: no renderer, text will not be drawn");

    TextBitmap bitmap;
    std::unique_lock<std::mutex> lock(mutex);
    while (true) {
        wake.wait(lock, [&]() { return stopping || !forgotten.empty() || any_dirty(); });
        if (stopping)
            break;

        if (!forgotten.empty()) {
            std::vector<uint64_t> ids;
            ids.swap(forgotten);

            lock.unlock();
            if (renderer)
                for (uint64_t id: ids)
                    renderer->forget(id);
            lock.lock();
            continue;
        }

        std::shared_ptr<TextRenderSource> source = pick_source();
        if (!source)
            continue;

        TextRenderParams params = std::move(source->pending);
        source->pending = TextRenderParams();
        source->dirty = false;
        current = source.get();
        lock.unlock();

        const auto start = render_clock::now();
        bool uploaded = false;
        if (renderer) {
            try {
                uploaded = run_job(*source, params, *renderer, bitmap);
            } catch (...) {
                error_log("caption text source %llu: drawing failed", (unsigned long long) source->id);
            }
        }
        const auto cost = std::chrono::duration_cast<std::chrono::nanoseconds>(render_clock::now() - start);

        lock.lock();
        source->last_cost_ns = (uint64_t) cost.count();
        source->last_job_failed = !uploaded;
        current = nullptr;
        job_done.notify_all();
    }
    lock.unlock();

    renderer.reset();
}

bool TextRenderService::run_job(TextRenderSource &source, const TextRenderParams &params, TextRenderer &renderer,
                                TextBitmap &bitmap) {
    const auto start = render_clock::now();
    const bool rendered = renderer.render(source.id, params, bitmap);
    const auto drawn = render_clock::now();

    UploadStats stats;
    if (rendered && bitmap.cx && bitmap.cy)
        upload(source, bitmap, stats);

    debug_log("caption text source %llu: %ux%u, draw %.2f ms, graphics lock wait %.2f ms, copy %.2f ms, "
              "total %.2f ms, new texture %d, uploaded %d",
              (unsigned long long) source.id, bitmap.cx, bitmap.cy, elapsed_ms(start, drawn),
              stats.lock_wait_ms, stats.copy_ms, elapsed_ms(start, render_clock::now()),
              (int) stats.created, (int) stats.uploaded);
    return stats.uploaded;
}

void TextRenderService::create_back_texture(TextRenderSource &source, uint32_t cx, uint32_t cy, bool shrink) {
    TextTexture &back = source.back;
    const TextTextureSize wanted = text_texture_wanted_size(cx, cy);

    TextTextureSize sizes[3];
    sizes[0] = text_texture_grown_size(back.cap_cx, back.cap_cy, wanted);
    sizes[1] = wanted;
    sizes[2].cx = cx;
    sizes[2].cy = cy;

    if (back.texture)
        gpu->destroy(back.texture);
    back = TextTexture();

    // a size the device refused once is not asked for again by this source
    TextTextureSize refused;
    for (int level = std::max(source.create_level, shrink ? 1 : 0); level < 3; level++) {
        const TextTextureSize size = sizes[level];
        if (size.cx == refused.cx && size.cy == refused.cy)
            continue;

        back.texture = gpu->create(size.cx, size.cy);
        if (!back.texture) {
            refused = size;
            continue;
        }

        back.cap_cx = size.cx;
        back.cap_cy = size.cy;
        if (level > source.create_level) {
            source.create_level = level;
            warn_log("caption text source %llu: no room for larger textures, using %ux%u for a %ux%u text",
                     (unsigned long long) source.id, size.cx, size.cy, cx, cy);
        }
        return;
    }
}

void TextRenderService::upload(TextRenderSource &source, const TextBitmap &bitmap, UploadStats &stats) {
    const uint32_t cx = bitmap.cx;
    const uint32_t cy = bitmap.cy;
    const size_t row = (size_t) cx * 4;
    if (cx > TEXTURE_MAX_SIZE || cy > TEXTURE_MAX_SIZE || bitmap.pixels.size() < row * cy) {
        warn_log("caption text source %llu: unusable %ux%u bitmap, skipping this update",
                 (unsigned long long) source.id, cx, cy);
        return;
    }

    TextTexture &back = source.back;
    const TextTextureSize wanted = text_texture_wanted_size(cx, cy);

    auto wait_start = render_clock::now();
    gpu->enter();
    stats.lock_wait_ms += elapsed_ms(wait_start, render_clock::now());

    const uint64_t epoch = loss_epoch.load();

    bool was_ready;
    {
        std::lock_guard<std::mutex> lock(source.state_mutex);
        was_ready = source.back_ready;
        source.back_ready = false;
    }

    const bool fits = back.texture && back.cap_cx >= cx && back.cap_cy >= cy;
    bool shrink = false;
    if (fits && text_texture_oversized(back.cap_cx, back.cap_cy, wanted))
        shrink = ++back.oversized_uploads >= SHRINK_AFTER_OVERSIZED_UPLOADS;
    else
        back.oversized_uploads = 0;

    const bool replace = !fits || shrink;
    if (replace) {
        create_back_texture(source, cx, cy, shrink);
        stats.created = true;
    }

    uint8_t *data = nullptr;
    uint32_t linesize = 0;
    const bool mapped = back.texture && gpu->map(back.texture, &data, &linesize) && data;
    if (!mapped && !replace && was_ready) {
        // the earlier upload in this texture is intact and has not been shown yet
        std::lock_guard<std::mutex> lock(source.state_mutex);
        source.back_ready = true;
    }
    gpu->leave();

    if (mapped != !source.upload_failing) {
        source.upload_failing = !mapped;
        if (mapped)
            info_log("caption text source %llu: texture available again", (unsigned long long) source.id);
        else
            warn_log("caption text source %llu: no texture for %ux%u, text is not updated until there is one",
                     (unsigned long long) source.id, cx, cy);
    }
    if (!mapped)
        return;

    const bool extra_col = back.cap_cx > cx;
    const bool extra_row = back.cap_cy > cy;
    const size_t out_row = row + (extra_col ? 4 : 0);

    bool copied = false;
    if (linesize >= out_row) {
        const auto copy_start = render_clock::now();
        std::lock_guard<std::mutex> lock(copy_mutex);
        if (loss_epoch.load() == epoch) {
            // the mapped memory is written only, the edge pixels are read from the bitmap
            const uint8_t *pixels = bitmap.pixels.data();
            const uint32_t rows = cy + (extra_row ? 1 : 0);
            for (uint32_t y = 0; y < rows; y++) {
                const uint8_t *from = pixels + (size_t) std::min(y, cy - 1) * row;
                uint8_t *to = data + (size_t) y * linesize;
                memcpy(to, from, row);
                if (extra_col)
                    memcpy(to + row, from + row - 4, 4);
            }
            copied = true;
        }
        stats.copy_ms = elapsed_ms(copy_start, render_clock::now());
    } else {
        warn_log("caption text source %llu: mapped line of %u bytes is too short for %ux%u, skipping this update",
                 (unsigned long long) source.id, linesize, cx, cy);
    }

    wait_start = render_clock::now();
    gpu->enter();
    stats.lock_wait_ms += elapsed_ms(wait_start, render_clock::now());
    if (loss_epoch.load() == epoch) {
        gpu->unmap(back.texture);
        if (copied) {
            // inside the graphics lock, so a device rebuild cannot fall between the unmap and this
            std::lock_guard<std::mutex> lock(source.state_mutex);
            back.cx = cx;
            back.cy = cy;
            source.back_ready = true;
            stats.uploaded = true;
        }
    }
    gpu->leave();
}
