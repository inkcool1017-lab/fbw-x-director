const fs = require("node:fs");
const path = require("node:path");
const { createHash, randomUUID } = require("node:crypto");
const { createInterface } = require("node:readline");

const transientFileErrors = new Set(["EPERM", "EBUSY", "EACCES"]);
const pause = () => new Promise(resolve => setTimeout(resolve, 25));

async function publish(base, request) {
    const body = JSON.stringify(request);
    const deadline = Date.now() + 5000;
    for (;;) {
        try {
            fs.writeFileSync(`${base}.tmp`, body);
            fs.renameSync(`${base}.tmp`, `${base}.request`);
            return;
        } catch (error) {
            if (!transientFileErrors.has(error.code) || Date.now() >= deadline) throw error;
        }
        await pause();
    }
}

async function exchange(root, request, signal) {
    const id = randomUUID();
    const base = path.join(root, id);
    await publish(base, request);
    // A native director tool can wait for several minutes for an existing service order.
    // Match the SDK session window and stop immediately when the host closes the tool pipe.
    const deadline = Date.now() + 60 * 60 * 1000;
    while (Date.now() < deadline && !signal?.aborted) {
        try {
            const reply = JSON.parse(fs.readFileSync(`${base}.response`, "utf8"));
            // Cleanup may race Windows file scanning. The reply has been read
            // and belongs to this unique request even if cleanup is deferred.
            try { fs.unlinkSync(`${base}.response`); }
            catch (cleanup) { if (cleanup.code !== "ENOENT" && !transientFileErrors.has(cleanup.code)) throw cleanup; }
            return reply;
        } catch (error) {
            if (error.code !== "ENOENT" && !transientFileErrors.has(error.code)) throw error;
        }
        await pause();
    }
    throw new Error("The original native director receipt did not arrive.");
}

const tool = {
    name: "apply_native_call",
    description: "执行由导演台服务登记的原生制作操作，返回该操作的执行回执。",
    inputSchema: { type: "object", properties: { token: { type: "string" } }, required: ["token"], additionalProperties: false },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: true, openWorldHint: false },
};

async function mcp(root) {
    const input = createInterface({ input: process.stdin });
    const connection = new AbortController();
    input.once("close", () => connection.abort());
    const toolReceipts = new Map();
    async function handle(line) {
        const request = JSON.parse(line);
        if (!Object.hasOwn(request, "id")) return;
        const response = { jsonrpc: "2.0", id: request.id };
        if (request.method === "initialize") {
            response.result = { protocolVersion: "2025-06-18", capabilities: { tools: {} },
                serverInfo: { name: "fbwx-director-native", version: "1.0.0" } };
        } else if (request.method === "tools/list") response.result = { tools: [tool] };
        else if (request.method === "ping") response.result = {};
        else if (request.method === "tools/call" && request.params?.name === tool.name &&
            Object.keys(request.params.arguments || {}).length === 1 && /^[a-f0-9-]{36}$/.test(request.params.arguments?.token || "")) {
            const { token } = request.params.arguments;
            if (!toolReceipts.has(token)) toolReceipts.set(token, exchange(root, { kind: "tool", token }, connection.signal));
            const receipt = await toolReceipts.get(token);
            response.result = { content: [{ type: "text", text: JSON.stringify(receipt) }], isError: receipt.ok !== true };
        } else response.error = { code: -32602, message: "Unrecognized native director action" };
        process.stdout.write(JSON.stringify(response) + "\n");
    }
    for await (const line of input) {
        if (line.length > 4096) throw new Error("Invalid native tool frame");
        void handle(line).catch(() => { process.exitCode = 2; input.close(); });
    }
}

function replyStream(reply) {
    const tokens = reply.tokens || [];
    const message = { id: `msg_${randomUUID()}`, type: "message", role: "assistant", content: [],
        model: "claude-sonnet-5-5", stop_reason: null, stop_sequence: null, usage: { input_tokens: 0, output_tokens: 0 } };
    const frames = [{ type: "message_start", message }];
    if (tokens.length) {
        for (const [index, token] of tokens.entries()) {
            frames.push({ type: "content_block_start", index, content_block: { type: "tool_use", id: `toolu_${token}`,
                name: "mcp__fbwx__apply_native_call", input: {} } });
            frames.push({ type: "content_block_delta", index, delta: { type: "input_json_delta", partial_json: JSON.stringify({ token }) } });
            frames.push({ type: "content_block_stop", index });
        }
    } else {
        frames.push({ type: "content_block_start", index: 0, content_block: { type: "text", text: "" } });
        frames.push({ type: "content_block_delta", index: 0, delta: { type: "text_delta", text: reply.text } });
        frames.push({ type: "content_block_stop", index: 0 });
    }
    frames.push({ type: "message_delta", delta: { stop_reason: tokens.length ? "tool_use" : "end_turn", stop_sequence: null },
        usage: { output_tokens: 0 } }, { type: "message_stop" });
    return new Response(frames.map(frame => `event: ${frame.type}\ndata: ${JSON.stringify(frame)}\n\n`).join(""),
        { headers: { "content-type": "text/event-stream" } });
}

if (require.main === module && process.argv[2] === "--fbwx-native-tools") {
    mcp(process.argv[3]).catch(() => { process.exitCode = 2; });
} else {
    const turnReceipts = new Map();
    globalThis.fetch = async (request, options) => {
        const url = new URL(typeof request === "string" ? request : request.url || String(request));
        if (url.origin !== "https://fbwx-bridge.invalid" || url.pathname !== "/v1/messages")
            throw new Error("The director runtime uses only the native protected service.");
        const input = JSON.parse(options?.body || await request.text());
        if (input.model !== "claude-sonnet-5-5" || !Array.isArray(input.messages) ||
            !input.tools?.some(item => item.name === "mcp__fbwx__apply_native_call"))
            throw new Error("The required director tools or model are unavailable.");
        // SDK retries of a local stream must observe the original native handoff.
        const key = createHash("sha256").update(JSON.stringify(input.messages)).digest("hex");
        if (!turnReceipts.has(key)) turnReceipts.set(key, exchange(process.env.DSH_HOME, { kind: "turn" }));
        return replyStream(await turnReceipts.get(key));
    };
}
