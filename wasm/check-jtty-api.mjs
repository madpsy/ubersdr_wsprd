// The JTTY package's JavaScript API (jtty.mjs's JttyDecoder) against WSJT-X's
// receive context: every streaming case of tests/data/rjtty/stream, its
// audio pushed in uneven pieces (each file one reception, end() after it),
// every update as rjtty -0 prints it, line for line. One case again from a
// Float32Array (-1..1).
//   node wasm/check-jtty-api.mjs path/to/jtty.mjs [case-regex]
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const data = path.join(repo, "tests/data/rjtty/stream");
const [modPath, sel = "."] = process.argv.slice(2);
if (!modPath) {
    console.error("usage: node wasm/check-jtty-api.mjs path/to/jtty.mjs [case-regex]");
    process.exit(2);
}
const createJtty = (await import(pathToFileURL(path.resolve(modPath)).href)).default;
const jtty = await createJtty();

// As rjtty-check.sh: @dir is its .wav files in byte order, @file the file.
function expand(args) {
    const out = [];
    for (const a of args) {
        if (!a.startsWith("@")) { out.push(a); continue; }
        const p = path.join(repo, "recordings", a.slice(1));
        if (fs.statSync(p, { throwIfNoEntry: false })?.isDirectory())
            out.push(...fs.readdirSync(p).filter((f) => f.endsWith(".wav")).sort(
                (x, y) => Buffer.compare(Buffer.from(x), Buffer.from(y))).map((f) => path.join(p, f)));
        else out.push(p);
    }
    return out;
}
function line(u) {
    const text = u.text.replace(/["\\]/g, (c) => "\\" + c);
    return `{"id":${u.id},"freq":${u.freq.toFixed(1)},"start":${u.start.toFixed(3)},"latest":${u.latest.toFixed(3)},` +
        `"snr":${u.snr},"state":"${u.state}","text":"${text}"}`;
}
const PIECES = [1, 4800, 3456, 12000, 777, 65536, 2];
function run(name, float) {
    const args = fs.readFileSync(path.join(data, name + ".args"), "utf8").trim().split(/\s+/);
    const [nsps, nfa, nfb, f0, ftol] = args.slice(0, 5).map(Number);
    const files = expand(args.slice(6));
    const dec = new jtty.JttyDecoder({ nsps, nfa, nfb, f0, ftol });
    const lines = [];
    for (const file of files) {
        const bytes = fs.readFileSync(file);
        const body = bytes.subarray(Math.min(44, bytes.length));
        const n = body.length >> 1;
        const s = new Int16Array(n);
        for (let i = 0; i < n; i++) s[i] = body.readInt16LE(2 * i);
        let at = 0, k = 0;
        while (at < n) {
            const m = Math.min(PIECES[k++ % PIECES.length], n - at);
            const piece = s.subarray(at, at + m);
            const got = float ? dec.push(Float32Array.from(piece, (v) => v / 32767)) : dec.push(piece);
            for (const u of got) lines.push(line(u));
            at += m;
        }
        for (const u of dec.end()) lines.push(line(u));
    }
    dec.delete();
    const want = fs.readFileSync(path.join(data, name + ".ndjson"), "utf8");
    const have = lines.map((l) => l + "\n").join("");
    return have === want;
}

// The options are optional.
{
    const d = new jtty.JttyDecoder();
    d.push(new Int16Array(12000));
    d.end();
    d.delete();
}

const re = new RegExp(sel);
const cases = fs.readdirSync(data).filter((f) => f.endsWith(".args")).map((f) => f.slice(0, -5)).filter((c) => re.test(c)).sort();
let failed = 0;
for (const c of cases) {
    const ok = run(c, false);
    if (!ok) failed++;
    console.log(`${ok ? "ok  " : "FAIL"} ${c}`);
}
if (cases.includes("st-s384-cq")) {
    const ok = run("st-s384-cq", true);
    if (!ok) failed++;
    console.log(`${ok ? "ok  " : "FAIL"} st-s384-cq (Float32Array)`);
}
console.log(`jtty API: ${cases.length + (cases.includes("st-s384-cq") ? 1 : 0) - failed} of ` +
    `${cases.length + (cases.includes("st-s384-cq") ? 1 : 0)} as WSJT-X's receive context`);
process.exit(failed ? 1 : 0);
