#!/usr/bin/env node
import { spawn, spawnSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";

const FLAVORS = {
  standard: "com.botwrecomp.android",
  antutu: "com.antutu.ABenchMark",
};
const ACTIVITY = "com.botwrecompandroid.BOTWRecompAndroidActivity";
const LOGCAT_TAGS = [
  "BOTWRecompAndroid:V",
  "SDL:V",
  "DEBUG:V",
  "libc:F",
  "AndroidRuntime:E",
  "*:S",
];

function parseArgs(argv) {
  const opts = {
    flavor: "standard",
    buildType: "debug",
    apk: null,
    duration: 30,
    env: "",
    serial: process.env.ANDROID_SERIAL || "",
    noInstall: false,
    noScratch: false,
    keepRunning: false,
    logFile: path.resolve(".bench_logs", "last.log"),
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => {
      if (i + 1 >= argv.length) throw new Error(`Missing value for ${a}`);
      return argv[++i];
    };
    if (a === "--flavor") opts.flavor = next();
    else if (a === "--build-type") opts.buildType = next();
    else if (a === "--apk") opts.apk = next();
    else if (a === "--duration") opts.duration = Number(next());
    else if (a === "--env") opts.env = next();
    else if (a === "--serial") opts.serial = next();
    else if (a === "--log-file") opts.logFile = path.resolve(next());
    else if (a === "--no-install") opts.noInstall = true;
    else if (a === "--no-scratch") opts.noScratch = true;
    else if (a === "--keep-running") opts.keepRunning = true;
    else if (a === "-h" || a === "--help") {
      console.log(
        "Usage: node bench_run.mjs [--flavor standard|antutu] [--build-type debug|release] [--apk <path>] [--duration 30] [--env K=V,...] [--serial <id>] [--no-install] [--no-scratch] [--keep-running]"
      );
      process.exit(0);
    } else {
      throw new Error(`Unknown argument: ${a}`);
    }
  }
  if (!FLAVORS[opts.flavor]) {
    throw new Error(`Invalid --flavor '${opts.flavor}' (expected standard|antutu)`);
  }
  if (!["debug", "release"].includes(opts.buildType)) {
    throw new Error(`Invalid --build-type '${opts.buildType}' (expected debug|release)`);
  }
  if (!Number.isFinite(opts.duration) || opts.duration <= 0) {
    throw new Error(`Invalid --duration '${opts.duration}'`);
  }
  if (!opts.apk) {
    opts.apk = path.resolve(
      "android",
      "botwrecompandroid",
      "app",
      "build",
      "outputs",
      "apk",
      opts.flavor,
      opts.buildType,
      `app-${opts.flavor}-${opts.buildType}.apk`
    );
  }
  return opts;
}

function adbArgs(serial, args) {
  return serial ? ["-s", serial, ...args] : args;
}

function runAdb(serial, args, label) {
  const res = spawnSync("adb", adbArgs(serial, args), { encoding: "utf8" });
  if (res.error) throw new Error(`${label}: ${res.error.message}`);
  if (res.status !== 0) {
    const detail = (res.stderr || res.stdout || "").trim().split(/\r?\n/).slice(-4).join(" | ");
    throw new Error(`${label} failed (rc=${res.status}): ${detail}`);
  }
  return (res.stdout || "").trim();
}

function buildEnvString(pkg, opts) {
  const parts = ["LARECOMP_NO_LAUNCHER=1"];
  const userEntries = opts.env ? opts.env.split(",").map((s) => s.trim()).filter(Boolean) : [];
  const hasKey = (k) => userEntries.some((e) => e.startsWith(`${k}=`));
  if (!opts.noScratch && !hasKey("LARECOMP_BENCHMARK")) {
    const base = `/sdcard/Android/data/${pkg}/files/_bench_vulkan_ab`;
    if (!hasKey("LARECOMP_SAVE_DIR")) parts.push(`LARECOMP_SAVE_DIR=${base}/save`);
    if (!hasKey("LARECOMP_SETTINGS")) parts.push(`LARECOMP_SETTINGS=${base}/settings.ini`);
  }
  parts.push(...userEntries);
  return parts.join(",");
}

function captureLogcat(serial, durationSec, logFile) {
  fs.mkdirSync(path.dirname(logFile), { recursive: true });
  return new Promise((resolve, reject) => {
    const out = fs.createWriteStream(logFile, { encoding: "utf8" });
    const child = spawn("adb", adbArgs(serial, ["logcat", "-v", "time", ...LOGCAT_TAGS]), {
      stdio: ["ignore", "pipe", "pipe"],
    });
    let stderrBuf = "";
    child.stdout.pipe(out);
    child.stderr.on("data", (d) => {
      stderrBuf += d.toString("utf8");
    });
    child.on("error", (err) => {
      out.end();
      reject(err);
    });
    const timer = setTimeout(() => {
      child.kill();
    }, Math.round(durationSec * 1000));
    child.on("close", () => {
      clearTimeout(timer);
      out.end(() => resolve(stderrBuf.trim()));
    });
  });
}

function avg(arr) {
  return arr.length ? arr.reduce((a, b) => a + b, 0) / arr.length : null;
}

function percentile(arr, p) {
  if (!arr.length) return null;
  const sorted = [...arr].sort((a, b) => a - b);
  const idx = Math.min(sorted.length - 1, Math.max(0, Math.ceil((p / 100) * sorted.length) - 1));
  return sorted[idx];
}

function fmt(n, digits = 2) {
  return n === null || !Number.isFinite(n) ? "n/a" : n.toFixed(digits);
}

function summarizeLog(logText) {
  const lines = logText.split(/\r?\n/);
  const crashes = [];
  const crashSeen = new Set();
  const vkErrors = [];
  const vkErrSeen = new Set();
  const fpsVals = [];
  const maxGapVals = [];
  const waitMsVals = [];
  const compileCounts = [];
  const pacePeriods = [];
  const paceBusy = [];
  const paceGpu = [];
  const paceRender = [];
  const paceBlocked = [];
  const hitches = [];
  const benchSummaries = [];
  let gpuLine = "";
  let capLine = "";

  const crashRe = /\b(SIGSEGV|SIGABRT|SIGBUS|SIGILL|Fatal signal|FATAL EXCEPTION|FATAL:|device fault)\b|AndroidRuntime:\s+FATAL/;
  const vkErrRe = /\b(VK_ERROR_[A-Z0-9_]+|VkResult\s*[=:]\s*-\d+|validation error|VUID-[A-Za-z0-9_-]+)\b/i;
  const vkFpsRe = /\[vk\]\s+t=[\d.]+\s+frame\s+\d+\s+([\d.]+)\s+fps\s+max\s+([\d.]+)ms\b(.*)/;
  const waitRe = /\bwait\s+([\d.]+)ms\b/;
  const compRe = /\bcompile\s+(\d+)\b/;
  const paceRe = /\[pace\]\s+period\s+([\d.]+)\s+blocked\s+([\d.]+)\s+busy\s+([\d.]+)\s+ms\b(.*)/;
  const paceTailRe = /\brender\s+([\d.]+)\s+gpu\s+([\d.]+)\b/;
  const hitchRe = /\[hitch\]\s+frame\s+\d+:\s+([\d.]+)\s+ms\b/;

  for (const raw of lines) {
    if (!gpuLine && raw.includes("[vk] using ")) gpuLine = raw.slice(raw.indexOf("[vk] using ")).trim();
    if (!capLine && raw.includes("[vk-cap] gpu ")) capLine = raw.slice(raw.indexOf("[vk-cap] gpu ")).trim();
    if (raw.includes("[benchmark]") && (raw.includes("GPU p50") || raw.includes("harness_error"))) {
      benchSummaries.push(raw.slice(raw.indexOf("[benchmark]")).trim());
    }
    if (crashRe.test(raw)) {
      const cleaned = raw.replace(/^\d{2}-\d{2}\s+\d{2}:\d{2}:\d{2}\.\d+\s+/, "").trim();
      if (!crashSeen.has(cleaned)) {
        crashSeen.add(cleaned);
        crashes.push(cleaned);
      }
    }
    if (vkErrRe.test(raw)) {
      const cleaned = raw.replace(/^\d{2}-\d{2}\s+\d{2}:\d{2}:\d{2}\.\d+\s+/, "").trim();
      if (!vkErrSeen.has(cleaned)) {
        vkErrSeen.add(cleaned);
        vkErrors.push(cleaned);
      }
    }
    const fm = vkFpsRe.exec(raw);
    if (fm) {
      fpsVals.push(Number(fm[1]));
      maxGapVals.push(Number(fm[2]));
      const wm = waitRe.exec(fm[3]);
      if (wm) waitMsVals.push(Number(wm[1]));
      const cm = compRe.exec(fm[3]);
      if (cm) compileCounts.push(Number(cm[1]));
    }
    const pm = paceRe.exec(raw);
    if (pm) {
      pacePeriods.push(Number(pm[1]));
      paceBlocked.push(Number(pm[2]));
      paceBusy.push(Number(pm[3]));
      const pt = paceTailRe.exec(pm[4]);
      if (pt) {
        paceRender.push(Number(pt[1]));
        paceGpu.push(Number(pt[2]));
      }
    }
    const hm = hitchRe.exec(raw);
    if (hm) hitches.push(Number(hm[1]));
  }

  const p99Period = percentile(pacePeriods, 99);
  const low1FromPace = p99Period && p99Period > 0 ? 1000 / p99Period : null;
  const maxGapP99 = percentile(maxGapVals, 99);
  const low1Proxy = maxGapP99 && maxGapP99 > 0 ? 1000 / maxGapP99 : null;
  const totalCompiles = compileCounts.reduce((a, b) => a + b, 0);

  return {
    totalLines: lines.length,
    gpuLine: capLine || gpuLine || "n/a",
    crashes,
    vkErrors,
    fpsSamples: fpsVals.length,
    avgFps: avg(fpsVals),
    minFps: fpsVals.length ? Math.min(...fpsVals) : null,
    avgMaxGapMs: avg(maxGapVals),
    worstGapMs: maxGapVals.length ? Math.max(...maxGapVals) : null,
    avgWaitMs: avg(waitMsVals),
    totalCompiles,
    paceSamples: pacePeriods.length,
    avgPeriodMs: avg(pacePeriods),
    p99PeriodMs: p99Period,
    low1Fps: low1FromPace ?? low1Proxy,
    low1Source: low1FromPace !== null ? "pace-p99" : low1Proxy !== null ? "vk-maxgap-p99" : "n/a",
    avgBusyMs: avg(paceBusy),
    avgGpuMs: avg(paceGpu),
    avgRenderMs: avg(paceRender),
    avgBlockedMs: avg(paceBlocked),
    hitchCount: hitches.length,
    worstHitchMs: hitches.length ? Math.max(...hitches) : null,
    benchSummaries: benchSummaries.slice(-3),
  };
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const pkg = FLAVORS[opts.flavor];

  if (!opts.noInstall) {
    if (!fs.existsSync(opts.apk)) {
      throw new Error(`APK not found: ${opts.apk}`);
    }
    runAdb(opts.serial, ["install", "-r", opts.apk], "adb install -r");
  }

  runAdb(opts.serial, ["shell", "am", "force-stop", pkg], "adb force-stop");
  runAdb(opts.serial, ["logcat", "-c"], "adb logcat -c");

  const envStr = buildEnvString(pkg, opts);
  runAdb(
    opts.serial,
    ["shell", "am", "start", "-n", `${pkg}/${ACTIVITY}`, "--es", "env", envStr],
    "adb am start"
  );

  await captureLogcat(opts.serial, opts.duration, opts.logFile);

  if (!opts.keepRunning) {
    try {
      runAdb(opts.serial, ["shell", "am", "force-stop", pkg], "adb post force-stop");
    } catch {
      // Best-effort stop after capture.
    }
  }

  const rawLog = fs.readFileSync(opts.logFile, "utf8");
  const s = summarizeLog(rawLog);
  const relLog = path.relative(process.cwd(), opts.logFile).replace(/\\/g, "/");

  const outLines = [
    `[vulkan-ab] pkg=${pkg} flavor=${opts.flavor}/${opts.buildType} duration=${opts.duration}s lines=${s.totalLines} log=${relLog}`,
    `[gpu] ${s.gpuLine}`,
    `[fps] samples=${s.fpsSamples} avg=${fmt(s.avgFps, 1)} min=${fmt(s.minFps, 1)} 1%low=${fmt(s.low1Fps, 1)} (${s.low1Source}) maxGapAvg=${fmt(s.avgMaxGapMs, 1)}ms worstGap=${fmt(s.worstGapMs, 1)}ms`,
    `[vk] gpuWaitAvg=${fmt(s.avgWaitMs, 1)}ms compiles=${s.totalCompiles} hitches(>50ms)=${s.hitchCount} worstHitch=${fmt(s.worstHitchMs, 1)}ms`,
    `[pace] samples=${s.paceSamples} periodAvg=${fmt(s.avgPeriodMs)}ms p99=${fmt(s.p99PeriodMs)}ms busy=${fmt(s.avgBusyMs)}ms gpu=${fmt(s.avgGpuMs)}ms render=${fmt(s.avgRenderMs)}ms blocked=${fmt(s.avgBlockedMs)}ms`,
  ];
  for (const b of s.benchSummaries) outLines.push(b);
  outLines.push(`[errors] crashes=${s.crashes.length} vkErrors=${s.vkErrors.length}`);
  for (const c of s.crashes.slice(0, 4)) outLines.push(`  CRASH: ${c.slice(0, 160)}`);
  for (const e of s.vkErrors.slice(0, 5)) outLines.push(`  VKERR: ${e.slice(0, 160)}`);

  console.log(outLines.slice(0, 25).join("\n"));

  const deviceLost = s.vkErrors.some((e) => e.includes("VK_ERROR_DEVICE_LOST"));
  if (s.crashes.length > 0 || deviceLost) {
    process.exit(2);
  }
}

main().catch((err) => {
  console.error(`[vulkan-ab] ERROR: ${err.message}`);
  process.exit(1);
});
