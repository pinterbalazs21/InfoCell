const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const { execFileSync } = require("node:child_process");

const root = path.resolve(__dirname, "../..");
const cli = process.env.INFOCELL_CLI || path.join(root, "build/Release/bin/infocell-cli" + (process.platform === "win32" ? ".exe" : ""));
const blank = (h, w) => Array.from({ length: h }, () => Array(w).fill(0));
const copy = g => g.map(row => [...row]);

function rotated(colors, turns, scale, ambiguous = false) {
    const [a, b, c, d] = colors;
    const input = blank(3 * scale + 2, 3 * scale + 8);
    let source = ambiguous ? [[0, a, 0], [b, a, c], [0, a, 0]] : [[0, a, b], [c, a, 0], [0, b, 0]];
    source.forEach((row, y) => row.forEach((v, x) => input[y + 1][x + 1] = v));
    for (let t = 0; t < turns; ++t) source = source.map((row, y) => row.map((_, x) => source[2 - x][y]));
    const output = copy(input);
    for (let y = 0; y < 3 * scale; ++y) for (let x = 0; x < 3 * scale; ++x) {
        const color = source[Math.floor(y / scale)][Math.floor(x / scale)];
        if (!color) continue;
        output[1 + y][6 + x] = color;
        input[1 + y][6 + x] = d;
    }
    return { input, output };
}

function layers(n, offset) {
    const input = blank(n, n), output = blank(n, n);
    for (let y = 0; y < n; ++y) for (let x = 0; x < n; ++x) {
        const depth = Math.min(x, y, n - 1 - x, n - 1 - y);
        output[y][x] = depth + offset;
        if (x === depth && y === depth) input[y][x] = depth + offset;
    }
    return { input, output };
}

function periodic(w, h, dx, dy) {
    const input = blank(h, w);
    input.forEach((row, y) => row.forEach((_, x) => row[x] = 1 + x % dx + dx * (y % dy)));
    const output = input.slice(1, 4).map(row => row.slice(2, 6));
    for (let y = 1; y < 4; ++y) input[y].fill(9, 2, 6);
    return { input, output };
}

const poses = [rotated([2, 3, 5, 6], 1, 2), rotated([4, 8, 1, 3], 2, 3)];
const test = rotated([5, 4, 9, 1], 3, 4);
const conflict = layers(9, 1);
conflict.input[0][1] = 5;
const cases = {
    forward: [poses, test, "correct"],
    reverse: [[...poses].reverse(), test, "correct"],
    ambiguous: [poses, rotated([4, 2, 1, 8], 1, 3, true), "abstain"],
    layers: [[layers(7, 2), layers(9, 3)], layers(13, 1), "correct"],
    conflict: [[layers(7, 2), layers(9, 3)], conflict, "abstain"],
    periodic: [[periodic(10, 10, 2, 2), periodic(12, 9, 3, 2)], periodic(11, 12, 2, 3), "correct"],
    insufficient: [[poses[0]], test, "none"],
};
const dir = fs.mkdtempSync(path.join(root, "build/correspondence-"));
try {
    for (const [id, [train, example]] of Object.entries(cases))
        fs.writeFileSync(path.join(dir, id + ".json"), JSON.stringify({ train, test: [example] }));
    const stdout = execFileSync(cli, ["loop", "--correspondence-only", "-d", dir], { encoding: "utf8" });
    const rows = stdout.split(/\r?\n/).filter(s => s.startsWith("{")).map(JSON.parse).filter(r => r.task);
    assert.equal(rows.length, Object.keys(cases).length);
    for (const r of rows) {
        assert(!r.error);
        assert.equal(r.test, cases[r.task][2], JSON.stringify(r));
    }
    const program = id => rows.find(r => r.task === id).program;
    assert.equal(program("forward"), program("reverse"));
    console.log(rows.length + " checks passed");
} finally {
    for (const id of Object.keys(cases)) fs.rmSync(path.join(dir, id + ".json"), { force: true });
    fs.rmdirSync(dir);
}
