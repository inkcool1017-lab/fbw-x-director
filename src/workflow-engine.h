#pragma once

#include "local-provider.h"
#include "store.h"
#include <atomic>
#include <functional>
#include <memory>

namespace WorkflowEngine {

using CancelFlag = std::shared_ptr<std::atomic_bool>;
using WaveProgressCallback = std::function<void(const Object &liveRun)>;

struct NodeExecution {
    bool ok = false;
    Object output;
    QString error;
    double latencyMs = 0.0;
    QString providerId;
    QString deployment;
};

struct QcVerdict {
    bool passed = true;
    bool hardPassed = true;
    bool semanticPassed = true;
    double score = 1.0;
    double hardScore = 1.0;
    double semanticScore = 1.0;
    QStringList issues;
    QString repairPromptHint;
    QString critique;
    Object breakdown;
};

// Injectable executor for deterministic offline testing and real runtime execution.
using NodeExecutor = std::function<NodeExecution(
    const Object &node, const Object &resolvedInput, const LocalProviders::Provider &provider,
    const QString &qcFeedback, int attempt)>;

// Optional custom QC evaluator (defaults to built-in structural + media quality gate).
using QcEvaluator = std::function<QcVerdict(const Object &node, const Object &output, const Object &qcSpec)>;

// Validates DAG schema, node IDs, dependency references, and acyclicity (Kahn's algorithm).
// Returns topological order of node IDs; throws Failure with descriptive message on invalid DAG.
QStringList validateAndOrder(const Object &workflow);

// Computes deterministic content-addressed digest for incremental DAG caching.
QString computeNodeDigest(const Object &node, const Object &resolvedInput, const QString &providerFingerprint,
                          const QMap<QString, QString> &upstreamDigests,
                          const QString &qualityTier = QStringLiteral("final"));

// Evaluates built-in quality gate (score, required_keys, non-empty text, min_width/min_height/min_duration).
QcVerdict evaluateQc(const Object &node, const Object &output, const Object &qcSpec);

// Built-in high-value SOP templates (Film Full Pipeline, Design Batch Factory, Character Consistency, Research Brief).
Array builtinTemplates();

// Template persistence in Store.
Array listTemplates(const Store &store);
void saveTemplate(Store &store, const Object &workflow);
Object loadTemplate(const Store &store, const QString &workflowId);

// Run persistence & execution lifecycle.
// Executes all ready nodes in topological order with:
//   - Content-addressed incremental cache (0ms hit for unchanged subgraphs)
//   - Adaptive telemetry-driven hybrid compute routing (online / local / remote_server)
//   - Quality-gated self-healing retry + automatic provider escalation with critique injection
//   - Independent branch fault isolation (sibling branches continue if one fails)
//   - Human-in-the-loop pause points (`human_gate`)
Object startRun(Store &store, const QString &projectId, const Object &workflow, const Object &inputs = {},
                const QString &preferredDeployment = {}, const NodeExecutor &executor = {},
                const QcEvaluator &qcEval = {}, const QString &qualityTier = QStringLiteral("final"),
                const CancelFlag &cancel = {}, const WaveProgressCallback &onWave = {});

Object resumeRun(Store &store, const QString &runId, const NodeExecutor &executor = {},
                 const QcEvaluator &qcEval = {}, const CancelFlag &cancel = {},
                 const WaveProgressCallback &onWave = {});

Object approveGate(Store &store, const QString &runId, const QString &nodeId, const QString &note = {},
                   const NodeExecutor &executor = {}, const QcEvaluator &qcEval = {},
                   const CancelFlag &cancel = {}, const WaveProgressCallback &onWave = {});

Object rerunNode(Store &store, const QString &runId, const QString &nodeId, bool bypassCache = true,
                 const NodeExecutor &executor = {}, const QcEvaluator &qcEval = {},
                 const CancelFlag &cancel = {}, const WaveProgressCallback &onWave = {});

// Natural-language Text-to-DAG compiler (invokes live LLM when configured, with deterministic instant fallback).
Object compileNaturalLanguageWorkflow(Store &store, const QString &instruction, const Object &baseWorkflow = {});

// Timecode-to-Node surgical patch: maps a review timecode back to its upstream DAG node, injects feedback, and reruns only impacted subgraph.
Object patchNodeByTimecode(Store &store, const QString &runId, double timecodeSec, const QString &feedbackNote,
                           const NodeExecutor &executor = {}, const QcEvaluator &qcEval = {},
                           const CancelFlag &cancel = {}, const WaveProgressCallback &onWave = {});

Object loadRun(const Store &store, const QString &runId);
Array listRuns(const Store &store, const QString &projectId = {});

Array runTests();

} // namespace WorkflowEngine
