#pragma once

namespace clipsapp::quick {
class Studio;
// At full shutdown only. Continue a transfer or start one deferred by replay.
// A cancelled transfer stays available on the next launch.
bool awaitAutomaticUpdate(Studio& window,bool pending);
}
