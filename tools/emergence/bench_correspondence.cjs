const assert = require("node:assert/strict");
const { execFile } = require("node:child_process");
const fs = require("node:fs");
const path = require("node:path");
const { promisify } = require("node:util");

const root = path.resolve(__dirname, "../..");
const folder = path.resolve(root, "../ARC-AGI-2/data/training");
const cli = process.env.INFOCELL_CLI || path.join(root, "build/Release/bin/infocell-cli" + (process.platform === "win32" ? ".exe" : ""));

async function run(ids, flag) {
    const { stdout } = await promisify(execFile)(cli, ["loop", flag, "-d", folder, "-i", ...ids], { maxBuffer: 8 << 20 });
    const rows = stdout.split(/\r?\n/).filter(s => s.startsWith("{")).map(JSON.parse).filter(r => r.task);
    assert.deepEqual(rows.map(r => r.task).sort(), [...ids].sort());
    assert(rows.every(r => !r.error));
    return rows;
}

function stats(rows) {
    const count = key => rows.filter(r => r.test === key).length;
    return { tasks: rows.length, pass2: count("correct"), top1: rows.filter(r => r.top1 === "correct").length,
        wrong: count("wrong"), abstain: count("abstain"), none: count("none") };
}

async function main() {
    const read = name => fs.readFileSync(path.join(root, "build", name + ".jsonl"), "utf8").trim().split(/\r?\n/).map(JSON.parse);
    const base = read(process.argv.slice(2).find(a => !a.startsWith("--")) || "explain-dev-final");
    const allowed = new Set(read("arc2-relations-dev").map(r => r.task));
    assert.equal(allowed.size, 275);
    assert.equal(base.length, 275);
    assert.deepEqual(new Set(base.map(r => r.task)), allowed);
    const started = Date.now();
    const isolated = await run([...allowed], "--correspondence-only");
    const hits = new Map(isolated.filter(r => r.test !== "none").map(r => [r.task, r]));
    const changed = base.filter(r => r.test === "none" && hits.has(r.task)).map(r => r.task);
    const replace = () => base.map(r => r.test === "none" && hits.has(r.task) ? hits.get(r.task) : r);
    console.log({ baseline: stats(base), isolated: stats(isolated), cachedMerge: stats(replace()), elapsedMs: Date.now() - started });
    if (!process.argv.includes("--verify")) return;
    const queue = [...changed];
    async function worker() {
        while (queue.length) {
            const id = queue.pop();
            const [r] = await run([id], "--correspondence");
            assert(r.program?.startsWith("correspond ") && r.test === hits.get(id).test, id);
            hits.set(id, r);
        }
    }
    await Promise.all(Array.from({ length: Math.min(6, queue.length) }, worker));
    console.log({ verified: changed.length, cachedMerge: stats(replace()), elapsedMs: Date.now() - started });
}

main().catch(e => { console.error(e); process.exitCode = 1; });
