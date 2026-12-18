#pragma once

#include "store.h"

namespace MemoryBank {

// Seeds 3 high-craft starter recipes if the studio memory bank is empty.
void ensureSeeds(Store &store);

// CRUD operations for cross-project Style DNA & winning prompt recipes.
Array list(const Store &store);
Object save(Store &store, Object entry);
bool remove(Store &store, const QString &id);
void markUsed(Store &store, const QString &id);

// Weighted semantic/tag search returning top recipes sorted by relevance & QC score.
Array search(const Store &store, const QString &query = {}, const QString &category = {}, int limit = 20);

// Automatically extracts high-QC (>= 0.85) winning prompts & model combinations from a workflow run.
int captureFromRun(Store &store, const Object &run);

// Closed-loop preference learning (Chosen = positive Style DNA, Rejected = negative avoidance rule).
Object recordPreference(Store &store, bool accepted, const QString &title, const QString &prompt,
                        const QString &reason = {}, const QString &pack = QStringLiteral("director"));

// Compiles a raw prompt with studio-learned positive Style DNA & negative avoidance constraints.
Object compilePromptWithPreferences(const Store &store, const QString &basePrompt, const QString &pack = {});

Array runTests();

} // namespace MemoryBank
