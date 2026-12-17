const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const root = path.resolve(__dirname, "../..");
function development(name) {
    return fs.readFileSync(path.join(root, "build", name + ".jsonl"), "utf8")
        .trim().split(/\r?\n/).map(line => JSON.parse(line));
}

function template(points) {
    const maps = [];
    for (let t = 0; t < 8; ++t) {
        const pose = points.map(([x, y]) => [
            (t & 1 ? -1 : 1) * (t & 4 ? y : x),
            (t & 2 ? -1 : 1) * (t & 4 ? x : y)
        ]);
        const left = Math.min(...pose.map(p => p[0]));
        const top = Math.min(...pose.map(p => p[1]));
        const cells = pose.map(([x, y]) => (y - top) * 32 + x - left);
        maps.push({cells, key: [...cells].sort((a, b) => a - b).join(",")});
    }
    const key = maps.map(m => m.key).sort()[0];
    const poses = maps.filter(m => m.key === key);
    const fixed = poses[0].cells.filter((v, i) => poses.every(m => m.cells[i] === v)).length;
    return {points, key, fixed, poses: poses.length};
}

function parts(grid, diagonal, multicolor) {
    const h = grid.length, w = grid[0].length;
    assert(w <= 30 && h <= 30);
    const counts = Array(10).fill(0);
    for (const c of grid.flat()) counts[c]++;
    const mode = counts.indexOf(Math.max(...counts));
    const bg = !counts[0] || (2 * counts[mode] > w * h && counts[mode] >= 4 * counts[0]) ? mode : 0;
    const seen = new Set(), objects = [];
    for (let y = 0; y < h; ++y) for (let x = 0; x < w; ++x) {
        if (grid[y][x] === bg || seen.has(y * w + x)) continue;
        const points = [[x, y]];
        seen.add(y * w + x);
        for (const [a, b] of points) {
            for (let dx = -1; dx <= 1; ++dx) for (let dy = -1; dy <= 1; ++dy) {
                const u = a + dx, v = b + dy;
                if ((!diagonal && dx && dy) || u < 0 || u >= w || v < 0 || v >= h) continue;
                if (seen.has(v * w + u) || grid[v][u] === bg) continue;
                if (!multicolor && grid[v][u] !== grid[y][x]) continue;
                points.push([u, v]);
                seen.add(v * w + u);
            }
        }
        if (points.length >= 3) objects.push(template(points));
    }
    return objects;
}

function analyze(tasks, diagonal, multicolor) {
    const result = {diagonal, multicolor, tasks: tasks.length};
    const specific = new Set();
    const add = (name, value = 1) => result[name] = (result[name] || 0) + Number(value);
    for (const demos of tasks) {
        const sources = demos.map(d => parts(d.input, diagonal, multicolor));
        const rows = demos.map(({input, output}, i) => {
            const same = input.length === output.length && input[0].length === output[0].length;
            const keep = same && input.flat().filter((v, j) =>
                output[Math.floor(j / input[0].length)][j % input[0].length] === v).length /
                (input.length * input[0].length);
            const targets = parts(output, diagonal, multicolor).filter(p =>
                !same || p.points.some(([x, y]) => input[y][x] !== output[y][x]));
            const repeated = sources[i].some(a => sources[i].some(b => a !== b && a.key === b.key));
            const hits = targets.map(p => sources[i].filter(s => s.key === p.key));
            let ambiguous = false;
            for (const h of hits) {
                if (h.length > 1 || h[0]?.poses > 1) ambiguous = true;
                if (h.length !== 1) continue;
                add("uniqueSource");
                if (h[0].poses === 1) continue;
                add("symmetric");
                add("pixels", h[0].points.length);
                add("fixed", h[0].fixed);
            }
            return {keep, repeated, ambiguous, hit: hits.some(h => h.length),
                other: sources.map(s => targets.some(p => s.some(q => q.key === p.key)))};
        });
        add("sameSize", rows.every(r => r.keep !== false));
        add("keep80", rows.every(r => r.keep > 0.8));
        add("keep90", rows.every(r => r.keep > 0.9));
        add("repeated", rows.some(r => r.repeated));
        add("ambiguous", rows.some(r => r.ambiguous));
        add("any", rows.some(r => r.hit));
        const all = rows.every(r => r.hit);
        add("all", all);
        if (rows.length < 2) continue;
        add("eligible");
        add("pairedAll", all);
        const exclusive = rows.filter((r, i) => r.hit && r.other.every((hit, j) => i === j || !hit));
        add("exclusiveAll", exclusive.length === rows.length);
        if (all && exclusive.length) specific.add(demos);
        let swaps = 0;
        for (let k = 1; k < rows.length; ++k)
            if (rows.every((r, i) => r.other[(i + k) % rows.length])) ++swaps;
        add("meanSwappedAll", swaps / (rows.length - 1));
        add("pairedOnly", all && swaps === 0);
        add("always", all && swaps === rows.length - 1);
    }
    result.exclusiveAnyAmongAll = specific.size;
    console.log(JSON.stringify(result));
    return specific;
}

const bar = template([[0, 0], [1, 0], [2, 0]]);
assert.equal(bar.key, template([[3, 5], [3, 4], [3, 3]]).key);
assert.equal(bar.fixed, 1);
assert.equal(template([[0, 0], [0, 1], [1, 0], [1, 1]]).fixed, 0);
assert.equal(template([[0, 0], [0, 1], [0, 2], [1, 2]]).poses, 1);
const base = development("explain-dev-base");
const allowed = new Set(development("arc2-relations-dev").map(r => r.task));
assert.equal(allowed.size, 275);
assert.equal(new Set(base.map(r => r.task)).size, 275);
assert.equal(base.length, 275);
const tasks = base.filter(r => r.test === "none").map(({task}) => {
    assert(allowed.has(task) && /^[a-f0-9]{8}$/.test(task));
    return JSON.parse(fs.readFileSync(path.join(root, "../ARC-AGI-2/data/training", task + ".json"), "utf8")).train;
});
const groups = [[false, false], [true, false], [true, true]].map(args => analyze(tasks, ...args));
console.log(JSON.stringify({union: new Set(groups.flatMap(g => [...g])).size,
    intersection: tasks.filter(t => groups.every(g => g.has(t))).length}));
