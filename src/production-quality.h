#pragma once

#include "store.h"

namespace ProductionQuality {

// Resolves deterministic cross-shot consistency anchors (adopted reference media, seed lineage, style DNA).
Object resolveShotAnchors(const Object &project, const QString &shotId);

// Generates standard UTF-8 SRT subtitle content from structured cues [{start, end, text}].
QString generateSrt(const Array &cues);

// Builds an FFmpeg filter_complex graph supporting dialogue priority, auto-ducked BGM, SFX mixing, and -14 LUFS loudnorm.
Object buildAudioMixFilter(bool hasDialogue, bool hasBgm, bool hasSfx, double bgmVolume = 0.35, double sfxVolume = 0.85);

Array runTests();

} // namespace ProductionQuality
