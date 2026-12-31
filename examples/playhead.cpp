// SPDX-License-Identifier: GPL-3.0-or-later
// A player can publish one status snapshot with each batch of queued PCM.
#include "bedhold.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>

// Change the label at the bed marker and after the reverse fade.
// 'frame' is the source frame reaching the speakers, always less than released.
static bool on_bed(const bh_status &s, std::uint64_t frame)
{
    if (frame < s.bed_start) return false;
    if (frame >= s.final_bed || frame < s.object_start) return true;
    return frame - s.object_start < BH_FADE;
}

int main()
{
    bh *raw = nullptr;
    if (bh_create(&raw, 1, -1) != BH_OK) return 1;
    std::unique_ptr<bh, decltype(&bh_destroy)> track(raw, bh_destroy);
    float bed[BH_MAX_BLOCK], scene[BH_MAX_BLOCK], out[BH_MAX_OUTPUT];
    for (int i = 0; i < BH_MAX_BLOCK; ++i) {
        bed[i] = 0.25f;
        scene[i] = -0.25f;
    }

    auto feed = [&](bh_event event, std::size_t count) {
        do {
            auto n = count > BH_MAX_BLOCK ? std::size_t(BH_MAX_BLOCK) : count;
            std::size_t written;
            if (bh_process(track.get(), event, bed, n, scene, event == BH_FAULT ? 0 : n,
                           out, BH_MAX_OUTPUT, &written) != BH_OK) std::exit(1);
            // Queue 'written' frames here, even on the final call.
            count -= n;
            event = BH_AUDIO;
        } while (count);
    };
    feed(BH_AUDIO, 480);
    feed(BH_FAULT, 240);
    feed(BH_FRESH, BH_DWELL);
    feed(BH_SYNC, BH_WINDOW);
    feed(BH_FAULT, 240);
    feed(BH_END, 0);

    bh_status s;
    if (bh_get_status(track.get(), &s) != BH_OK || s.released != 13728) return 1;
    bool previous = false;
    for (std::uint64_t frame = 0; frame < s.released; ++frame) {
        bool bed_now = on_bed(s, frame);
        if (!frame || previous != bed_now)
            std::printf("%u  %s\n", unsigned(frame), bed_now ? "Channels" : "Objects");
        if (bed_now != ((frame >= 480 && frame < 7104) || frame >= 13488)) return 1;
        previous = bed_now;
    }
}
