#pragma once

#include "store.h"
#include <functional>

namespace ProductionQuality {

struct DualQcResult {
    bool passed = true;
    bool hardPassed = true;
    bool semanticPassed = true;
    double score = 1.0;
    double hardScore = 1.0;
    double semanticScore = 1.0;
    QStringList hardIssues;
    QStringList semanticIssues;
    QString repairPromptHint;
    QString critique;

    Object toJson() const;
};

// Optional multimodal VLM hook for semantic consistency inspection (face/artifact/anchor alignment).
// Returns Object { "score": 0..1, "issues": [...], "repair_hint": "..." }.
using SemanticQcHook = std::function<Object(const Object &node, const Object &output, const Object &anchorContext)>;

// Resolves deterministic cross-shot consistency anchors (adopted reference media, seed lineage, style DNA).
Object resolveShotAnchors(const Object &project, const QString &shotId);

// Dual-layer automated QC:
//   Layer 1 (Hard Technical QC): non-empty payload, required keys, real image/media dimensions, duration, black-frame/silence checks.
//   Layer 2 (Semantic / VLM Consistency QC): VLM visual audit hook or anchor/style compliance + actionable repair_prompt_hint.
DualQcResult evaluateDualLayerQc(const Object &node, const Object &output, const Object &qcSpec,
                                 const Object &anchorContext = {}, const SemanticQcHook &vlmHook = {});

// Generates standard UTF-8 SRT subtitle content from structured cues [{start, end, text}].
QString generateSrt(const Array &cues);

// Builds an FFmpeg filter_complex graph supporting dialogue priority, auto-ducked BGM, SFX mixing, and -14 LUFS loudnorm.
Object buildAudioMixFilter(bool hasDialogue, bool hasBgm, bool hasSfx, double bgmVolume = 0.35, double sfxVolume = 0.85);

Array runTests();

} // namespace ProductionQuality
