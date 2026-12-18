#pragma once

#include "store.h"

namespace UsageAnalytics {

// Aggregates usage, tokens, multimodal outputs, cache savings, topology split, and cost estimates
// across Billing receipts, local/BYOK jobs, workflow runs, and provider telemetry.
// Pass empty projectId to aggregate across the entire studio workspace.
Object summarize(Store &store, const QString &projectId = {});

// Exports the ledger rows as UTF-8 BOM CSV (Excel / WPS ready).
QString toCsv(const Object &report);

Array runTests();

} // namespace UsageAnalytics
