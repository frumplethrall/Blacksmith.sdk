#!/usr/bin/env python3
"""
Blacksmith SDK (frumplethrall/Blacksmith.sdk) — Standalone Sealed SDK Auditor:
Zero-Contamination, Header Hygiene, Tooling Self-Tests, Zero-Rot Documentation,
Runnable Examples, and Out-of-Tree /tmp .patron Verification.
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

SDK_DIR = "build/sdk"
HOST_DYLIB = os.path.join(SDK_DIR, "lib", "blacksmith.bsmith")
BELLOWS_ARCHIVE = os.path.join(SDK_DIR, "lib", "libbs_bellows.a")
KH_DYLIB = os.path.join(SDK_DIR, "lib", "blacksmith_vk_khronos.bsmith")

FORBIDDEN_SYMS = re.compile(
    r"(subsys_vk|subsys_gdi|subsys_display|subsys_xess|subsys_fsr|subsys_dlss|"
    r"patron_vk|patron_gdi|patron_display|patron_xess|patron_fsr|patron_dlss|"
    r"p_vk_kit_spirv|bs_forge_ingress|bs_ingress_|bs_shopkeep_ingress|"
    r"bs_shopkeep_gdi_window|bs_gdi_window_host|bs_wine_|vk_cmd_|vk_pso_|vk_tex_mgr)",
    re.IGNORECASE,
)

FORBIDDEN_HOST_PATRON_SYMS = re.compile(r"(p_overlay_|patron_overlay)", re.IGNORECASE)

FORBIDDEN_HDR_RE = re.compile(
    r"^[ \t]*#[ \t]*(?:include|import)[ \t]*[<\"](?:Metal|AppKit|Foundation|Cocoa|"
    r"IOSurface|GameController|CoreHaptics|QuartzCore|AudioToolbox|AudioUnit|"
    r"CoreAudio|vulkan|windows\.h|wine)",
    re.MULTILINE,
)

STATIC_INLINE_RE = re.compile(r"^[ \t]*static[ \t]+(?:inline[ \t]+)?[A-Za-z_]", re.MULTILINE)

RETIRED_NAME_PATTERNS = (
    ("retired-DirectAIR", re.compile(r"direct[\s_-]?air", re.IGNORECASE)),
    ("retired-IR", re.compile(r"\bIR\b")),
    ("retired-Leaves", re.compile(r"\bLeaves\b")),
    ("retired-bs_log", re.compile(r"\b(?:BS_LOG_[A-Z0-9_]*|bs_log_[a-z0-9_]*|bs_nibbler_log)\b")),
    ("retired-bs_c2", re.compile(r"\b(?:bs_c2_[a-z0-9_]*|bs_wpb_c2_[a-z0-9_]*)\b", re.IGNORECASE)),
)

REQUIRED_DOCS = (
    "docs/ARCHITECTURE.md",
    "docs/RECOMP_SDK_GUIDE.md",
    "docs/WINE_PATRON_BRIDGE_GUIDE.md",
    "docs/OVERLAY_PLUGIN_GUIDE.md",
    "docs/API_REFERENCE.md",
    "docs/VERSIONING.md",
    "docs/SOURCE_AND_MASTERLIST_SPEC.md",
)

DOC_ALLOWLIST = {
    # Documented environment variables
    "BS_OVERLAY_DIR",
    "BS_OVERLAY_DISABLE_IPC",
    "P_GDI_HEADLESS",
    "P_GDI_TRACE",
    "BS_WINEDRV_LOG",
}


def run_cmd(cmd, env=None):
    return subprocess.run(cmd, capture_output=True, text=True, env=env)


def check_zero_contamination():
    for path in (HOST_DYLIB, BELLOWS_ARCHIVE):
        if not os.path.isfile(path):
            sys.exit(f"[FAIL] SDK Audit A: missing SDK binary {path}")
        res = run_cmd(["nm", "-g", path])
        if res.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit A: nm failed on {path}: {res.stderr}")
        hits = [line.strip() for line in res.stdout.splitlines() if FORBIDDEN_SYMS.search(line)]
        if hits:
            sys.exit(f"[FAIL] SDK Audit A: forbidden Wine/Vulkan/GDI symbol in {path}: {hits[:5]}")
        phits = [line.strip() for line in res.stdout.splitlines() if FORBIDDEN_HOST_PATRON_SYMS.search(line)]
        if phits:
            sys.exit(f"[FAIL] SDK Audit A: forbidden Overlay Patron symbol in {path}: {phits[:5]}")

    for banned in (
        os.path.join(SDK_DIR, "lib", "libp_overlay_client.dylib"),
        os.path.join(SDK_DIR, "include", "p_overlay_client.h"),
    ):
        if os.path.exists(banned):
            sys.exit(f"[FAIL] SDK Audit A: Patron artifact leaked into Blacksmith SDK: {banned}")
    stray_p_hdrs = sorted(glob.glob(os.path.join(SDK_DIR, "include", "p_*.h")))
    if stray_p_hdrs:
        sys.exit(f"[FAIL] SDK Audit A: Patron header(s) leaked into Blacksmith SDK: {stray_p_hdrs}")

    if not os.path.isfile(KH_DYLIB):
        sys.exit(f"[FAIL] SDK Audit A: missing Khronos bridge dylib {KH_DYLIB}")
    kh_exp = run_cmd(["nm", "-gU", KH_DYLIB])
    kh_syms = [ln.split()[-1] for ln in kh_exp.stdout.splitlines() if len(ln.split()) >= 3]
    if kh_syms != ["_bs_vk_khronos_get_factory_v1"]:
        sys.exit(f"[FAIL] SDK Audit A: unexpected exports in {KH_DYLIB}: {kh_syms}")


def check_dylib_deps_and_versions():
    for bsmith in (HOST_DYLIB, KH_DYLIB):
        hv = run_cmd(["otool", "-hv", bsmith])
        if hv.returncode != 0 or "DYLIB" not in hv.stdout:
            sys.exit(f"[FAIL] SDK Audit B: {bsmith} must be Mach-O MH_DYLIB:\n{hv.stdout}")
        cs = run_cmd(["codesign", "--verify", "--strict", bsmith])
        if cs.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit B: codesign --verify --strict failed on {bsmith}:\n{cs.stderr}")

    res_h = run_cmd(["otool", "-L", HOST_DYLIB])
    if res_h.returncode != 0:
        sys.exit(f"[FAIL] SDK Audit B: otool failed on {HOST_DYLIB}")
    for line in res_h.stdout.splitlines()[1:]:
        dep = line.strip().split(" ")[0]
        if dep and not dep.startswith(("/System/", "/usr/lib/", "@rpath/")):
            sys.exit(f"[FAIL] SDK Audit B: non-system dependency in {HOST_DYLIB}: {dep}")
        if dep and dep.endswith(".dylib") and not dep.startswith(("/System/", "/usr/lib/")):
            sys.exit(f"[FAIL] SDK Audit B: legacy non-system .dylib dependency in {HOST_DYLIB}: {dep}")

    res_k = run_cmd(["otool", "-L", KH_DYLIB])
    if res_k.returncode != 0:
        sys.exit(f"[FAIL] SDK Audit B: otool failed on {KH_DYLIB}")
    for line in res_k.stdout.splitlines()[1:]:
        dep = line.strip().split(" ")[0]
        if dep and dep not in ("/usr/lib/libSystem.B.dylib", "@rpath/blacksmith_vk_khronos.bsmith"):
            sys.exit(f"[FAIL] SDK Audit B: unexpected dependency in {KH_DYLIB}: {dep}")

    ver_hdr_path = os.path.join(SDK_DIR, "include", "bs_abi_version.h")
    ver_hdr = open(ver_hdr_path, encoding="utf-8").read()
    m_vs = re.search(r'^#define\s+BS_VER_STRING\s+"([^"]+)"', ver_hdr, re.M)
    m_ag = re.search(r"^#define\s+BS_ABI_GEN\s+(\d+)u", ver_hdr, re.M)
    m_vf = re.search(r"^#define\s+BS_VER_FEATURE\s+(\d+)u", ver_hdr, re.M)
    m_vp = re.search(r"^#define\s+BS_VER_FIX\s+(\d+)u", ver_hdr, re.M)
    if not (m_vs and m_ag and m_vf and m_vp):
        sys.exit(f"[FAIL] SDK Audit B: missing BS_VER_* / BS_ABI_GEN in {ver_hdr_path}")
    want_ver = m_vs.group(1)
    want_compat = f"{m_ag.group(1)}.0.0"
    want_cur = f"{m_ag.group(1)}.{min(int(m_vf.group(1)), 255)}.{min(int(m_vp.group(1)), 255)}"
    want_macho = f"(compatibility version {want_compat}, current version {want_cur})"
    for bsmith in (HOST_DYLIB, KH_DYLIB):
        ol = run_cmd(["otool", "-L", bsmith])
        if ol.returncode != 0 or want_macho not in ol.stdout:
            sys.exit(f"[FAIL] SDK Audit B: {bsmith} missing Mach-O version {want_macho}:\n{ol.stdout}")

    pc_path = os.path.join(SDK_DIR, "lib", "pkgconfig", "blacksmith-sdk.pc")
    pc_txt = open(pc_path, encoding="utf-8").read() if os.path.isfile(pc_path) else ""
    if not pc_txt or "blacksmith.bsmith" not in pc_txt:
        sys.exit(f"[FAIL] SDK Audit B: {pc_path} missing blacksmith.bsmith")
    if f"Version: {want_ver}" not in pc_txt:
        sys.exit(f"[FAIL] SDK Audit B: {pc_path} Version mismatch (expected {want_ver})")


def check_sdk_headers_and_tools():
    inc_dir = os.path.join(SDK_DIR, "include")
    hdrs = sorted(glob.glob(os.path.join(inc_dir, "*.h")))
    if len(hdrs) < 50:
        sys.exit(f"[FAIL] SDK Audit C: expected >=50 SDK headers in {inc_dir}, found {len(hdrs)}")
    for h in hdrs:
        txt = open(h, encoding="utf-8").read()
        if STATIC_INLINE_RE.search(txt):
            sys.exit(f"[FAIL] SDK Audit C: static/static inline function in SDK header {h}")
        if FORBIDDEN_HDR_RE.search(txt):
            sys.exit(f"[FAIL] SDK Audit C: forbidden ObjC/Metal/Vulkan/Win32 include in SDK header {h}")
        res = run_cmd(
            ["clang", "-arch", "arm64", "-std=c23", "-Wall", "-Wextra", "-Werror",
             "-x", "c", "-fsyntax-only", f"-I{inc_dir}", h]
        )
        if res.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit C: standalone C23 parse failed for {h}:\n{res.stderr}")

    hpps = sorted(glob.glob(os.path.join(inc_dir, "*.hpp")))
    if len(hpps) < 2:
        sys.exit(f"[FAIL] SDK Audit C: expected >=2 SDK C++ headers in {inc_dir}, found {len(hpps)}")
    for hp in hpps:
        if FORBIDDEN_HDR_RE.search(open(hp, encoding="utf-8").read()):
            sys.exit(f"[FAIL] SDK Audit C: forbidden ObjC/Metal/Vulkan/Win32 include in {hp}")
        res = run_cmd(
            ["clang++", "-arch", "arm64", "-std=c++20", "-Wall", "-Wextra", "-Werror",
             "-x", "c++", "-fsyntax-only", f"-I{inc_dir}", hp]
        )
        if res.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit C: standalone C++20 parse failed for {hp}:\n{res.stderr}")

    for req_rel in (
        "include/bs_abi_guest_rpc.h",
        "include/bs_abi_version.h",
        "include/bs_shopkeep_patron_manifest.h",
        "include/bs_shopkeep_policy.h",
        "include/bs_shopkeep_hotkeys.h",
        "include/bs_shopkeep_version.h",
        "share/blacksmith-sdk.mk",
        "share/p_plugin_entry.c",
        "share/p_plugin_entry.exp",
        "share/patrons.conf",
        "share/wine/bs_wine_patron_bridge.h",
        "share/wine/bs_wine_patron_bridge.c",
        "share/wine/bs_wine_patron_display.h",
        "share/wine/bs_wine_patron_display.c",
        "bin/bs-patron-pack",
        "bin/bs-patron-winegen",
        "bin/bs-source-audit",
        "lib/pkgconfig/blacksmith-sdk.pc",
        "LICENSE",
    ):
        req = os.path.join(SDK_DIR, req_rel)
        if not os.path.isfile(req):
            sys.exit(f"[FAIL] SDK Audit C: missing standalone SDK artifact {req}")

    for wpb_name in ("bs_wine_patron_bridge.h", "bs_wine_patron_display.h",
                     "bs_wine_patron_bridge.c", "bs_wine_patron_display.c"):
        wpb_p = os.path.join(SDK_DIR, "share", "wine", wpb_name)
        wpb_txt = open(wpb_p, encoding="utf-8").read()
        if wpb_name.endswith(".h") and STATIC_INLINE_RE.search(wpb_txt):
            sys.exit(f"[FAIL] SDK Audit C: static/static inline function in SDK Wine bridge header {wpb_p}")
        for tag, pat in RETIRED_NAME_PATTERNS:
            m = pat.search(wpb_txt)
            if m:
                sys.exit(f"[FAIL] SDK Audit C: [{tag}] retired symbol `{m.group(0)}` in {wpb_p}")

    wg = run_cmd([sys.executable, os.path.join(SDK_DIR, "bin", "bs-patron-winegen"), "--self-test"])
    if wg.returncode != 0:
        sys.exit(f"[FAIL] SDK Audit C: bs-patron-winegen --self-test failed:\n{wg.stdout}\n{wg.stderr}")

    sa = run_cmd([sys.executable, os.path.join(SDK_DIR, "bin", "bs-source-audit"), "--self-test"])
    if sa.returncode != 0:
        sys.exit(f"[FAIL] SDK Audit C: bs-source-audit --self-test failed:\n{sa.stdout}\n{sa.stderr}")

    sa_src = run_cmd([
        sys.executable,
        os.path.join(SDK_DIR, "bin", "bs-source-audit"),
        "--check-source", "blacksmith-source.json",
        "--version-header", os.path.join(inc_dir, "bs_abi_version.h"),
    ])
    if sa_src.returncode != 0:
        sys.exit(f"[FAIL] SDK Audit C: blacksmith-source.json failed audit:\n{sa_src.stdout}\n{sa_src.stderr}")

    with tempfile.TemporaryDirectory(prefix="bs_sdk_wg_") as wtmp:
        wconf = os.path.join(wtmp, "bridge.conf")
        wgen = os.path.join(wtmp, "gen")
        with open(wconf, "w", encoding="utf-8") as wf:
            wf.write(
                "dll = bs_a24_demo.dll\n"
                "capability = guest.rpc.a24_demo\n"
                "batch 1 Add(in x i32) -> void\n"
                "flush 2 Get() -> i64\n"
                "sync  3 Xor(in_buf s ptr, in n u32, out_buf d ptr, out c u32) -> u32\n"
            )
        gr = run_cmd([sys.executable, os.path.join(SDK_DIR, "bin", "bs-patron-winegen"), wconf, "--out-dir", wgen])
        if gr.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit C: bs-patron-winegen sample gen failed:\n{gr.stdout}\n{gr.stderr}")
        host_c = os.path.join(wgen, "bs_a24_demo_wine_host.c")
        cc = run_cmd(
            ["clang", "-arch", "arm64", "-std=c23", "-Wall", "-Wextra", "-Werror",
             "-fsyntax-only", f"-I{inc_dir}", f"-I{wgen}", host_c]
        )
        if cc.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit C: generated Wine host C23 compile failed:\n{cc.stderr}")
    return len(hdrs), len(hpps)


def collect_live_symbols():
    sym_files = (
        glob.glob(os.path.join(SDK_DIR, "include", "*.h"))
        + [
            os.path.join(SDK_DIR, "share", "wine", "bs_wine_patron_bridge.h"),
            os.path.join(SDK_DIR, "share", "wine", "bs_wine_patron_display.h"),
            os.path.join(SDK_DIR, "share", "blacksmith-sdk.mk"),
        ]
    )
    corpus = "\n".join(open(f, encoding="utf-8").read() for f in sym_files if os.path.isfile(f))
    return set(re.findall(r"\b(?:bs|BS|forge|FORGE)_[A-Za-z0-9_]+\b", corpus))


def verify_docs_text(doc_path, text, live_syms):
    errors = []
    for m in re.finditer(r"\[[^\]]+\]\(([^)]+)\)", text):
        target = m.group(1).split("#")[0].strip()
        if not target or target.startswith(("http://", "https://", "file://", "mailto:")):
            continue
        resolved = os.path.normpath(os.path.join(os.path.dirname(doc_path), target))
        if not os.path.exists(resolved):
            errors.append(f"{doc_path}: broken relative link '{target}' -> {resolved}")

    for ln_no, line in enumerate(text.splitlines(), 1):
        for tag, pat in RETIRED_NAME_PATTERNS:
            m = pat.search(line)
            if m:
                errors.append(f"{doc_path}:{ln_no}: [{tag}] retired name `{m.group(0)}`")

    stripped = re.sub(r"```.*?```", "", text, flags=re.DOTALL)
    for m in re.finditer(r"`([^`\n]+)`", stripped):
        tok = m.group(1).strip()
        if "*" in tok or "(" in tok or " " in tok or "/" in tok or "." in tok:
            continue
        if re.fullmatch(r"(?:bs|BS|forge|FORGE)_[A-Za-z0-9_]+", tok):
            if tok in DOC_ALLOWLIST or tok in live_syms:
                continue
            errors.append(f"{doc_path}: unresolved backticked symbol `{tok}`")
    return errors


def check_docs():
    live_syms = collect_live_symbols()
    all_errors = []
    for d in REQUIRED_DOCS:
        if not os.path.isfile(d):
            sys.exit(f"[FAIL] SDK Audit D: missing required doc {d}")
        sdk_copy = os.path.join(SDK_DIR, d)
        if not os.path.isfile(sdk_copy):
            sys.exit(f"[FAIL] SDK Audit D: missing SDK doc copy {sdk_copy}")
        all_errors.extend(verify_docs_text(d, open(d, encoding="utf-8").read(), live_syms))
    if all_errors:
        sys.exit("[FAIL] SDK Audit D: documentation rot detected:\n  " + "\n  ".join(all_errors[:15]))
    return len(REQUIRED_DOCS)


def check_examples(no_gpu=False):
    examples = (
        "examples/recomp_hello_metal4",
        "examples/present_hybrid_plugin",
    )
    sdk_abs = os.path.abspath(SDK_DIR)
    clean_env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
    target = "all" if no_gpu else "run"
    for ex in examples:
        res = run_cmd(["make", "-C", ex, f"BLACKSMITH_SDK={sdk_abs}", "clean", target], env=clean_env)
        run_cmd(["make", "-C", ex, f"BLACKSMITH_SDK={sdk_abs}", "clean"], env=clean_env)
        if res.returncode != 0:
            sys.exit(
                f"[FAIL] SDK Audit E: SDK example {ex} failed:\n"
                f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}"
            )
    return len(examples)


def check_oot_patron_sdk_build(no_gpu=False):
    sdk_abs = os.path.abspath(SDK_DIR)
    clean_env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
    with tempfile.TemporaryDirectory(prefix="bs_oot_patron_") as tmp:
        # Exercise a space-containing SDK path (mirrors ~/Library/Application Support/Blacksmith/SDK)
        sdk_spaced = os.path.join(tmp, "Application Support", "Blacksmith", "SDK")
        os.makedirs(os.path.dirname(sdk_spaced), exist_ok=True)
        os.symlink(sdk_abs, sdk_spaced)
        patrons_dir = os.path.join(tmp, "Patrons")
        os.makedirs(patrons_dir, exist_ok=True)
        with open(os.path.join(tmp, "hello_core.c"), "w", encoding="utf-8") as f:
            f.write(
                '#include "bs_bellows_mem_ops.h"\n'
                '#include "bs_forge_resource_contract.h"\n'
                '#include "bs_forge_runtime_contract.h"\n'
                '#include "bs_forge_services_contract.h"\n'
                '#include "bs_forge_sync_contract.h"\n'
                '#include "bs_forge_temper_contract.h"\n'
                '#include <stddef.h>\n'
                'typedef struct { uint32_t ok; } p_hello_ctx_t;\n'
                'static int hello_init(const bs_forge_services_v1_t *svc, void **out) {\n'
                '    if (!svc || !out) return BS_FORGE_ERR_INVALID;\n'
                '    const bs_forge_resource_service_v1_t *rs = bs_forge_lookup_resource_v1(svc);\n'
                '    const bs_forge_sync_service_v1_t *ss = bs_forge_lookup_sync_v1(svc);\n'
                '    const bs_forge_temper_service_v1_t *ts = bs_forge_lookup_temper_v1(svc);\n'
                '    if (!rs || !ss || !ts || !ts->profile || ts->profile->max_buffer_bytes == 0ull ||\n'
                '        ts->vt->clamp_buffer_bytes(ts->temper, 1024ull) != 1024ull) return BS_FORGE_ERR_NOENT;\n'
                '    p_hello_ctx_t *c = (p_hello_ctx_t *)bs_mem_host_calloc(NULL, 1u, sizeof(*c));\n'
                '    if (!c) return BS_FORGE_ERR_NOMEM;\n'
                '    c->ok = 1u;\n'
                '    if (svc->register_capability) {\n'
                '        bs_cap_desc_v1_t cap = {\n'
                '            (uint32_t)sizeof(bs_cap_desc_v1_t), BS_CAP_DOMAIN_FEATURE,\n'
                '            "feature.oot_hello", "oot.hello.1.0", BS_CAP_VERSION(1u, 0u, 0u),\n'
                '            BS_CAP_PRIO_DROPIN, BS_FORGE_ABI_VERSION, 0u, c\n'
                '        };\n'
                '        (void)svc->register_capability(svc->host_ctx, svc->self_service_id, &cap);\n'
                '    }\n'
                '    *out = c;\n'
                '    return BS_FORGE_OK;\n'
                '}\n'
                'static void hello_shutdown(void *ctx) { bs_mem_host_free(NULL, ctx); }\n'
                'static const bs_forge_services_contract_v1_t kHello = {\n'
                '    .size           = (uint32_t)sizeof(bs_forge_services_contract_v1_t),\n'
                '    .abi_version    = BS_FORGE_ABI_VERSION,\n'
                '    .service_id     = 0u,\n'
                '    .name           = "hello.v1",\n'
                '    .init           = hello_init,\n'
                '    .shutdown       = hello_shutdown,\n'
                '    .event_priority = BS_FORGE_PRIO_NORMAL,\n'
                '    .display_name   = "Out-of-Tree Hello Patron",\n'
                '};\n'
                'const bs_forge_services_contract_v1_t *p_hello_get_contract_v1(void) { return &kHello; }\n'
            )
        with open(os.path.join(tmp, "host_probe.c"), "w", encoding="utf-8") as f:
            f.write(
                '#include "bs_shopkeep_host.h"\n'
                '#include <stdio.h>\n'
                '#include <string.h>\n'
                'int main(int argc, char **argv) {\n'
                '    if (argc < 2) return 2;\n'
                '    bs_host_create_info_t ci;\n'
                '    memset(&ci, 0, sizeof(ci));\n'
                '    ci.size = (uint32_t)sizeof(ci);\n'
                '    ci.abi_version = BS_HOST_ABI_VERSION;\n'
                '    ci.window_mode = BS_HOST_WINDOW_HEADLESS;\n'
                '    bs_host_t *h = bs_host_create(&ci);\n'
                '    if (!h) { fprintf(stderr, "bs_host_create failed\\n"); return 3; }\n'
                '    uint32_t loaded = 0u;\n'
                '    int rc = bs_host_load_patrons_dir(h, argv[1], &loaded);\n'
                '    bs_cap_info_v1_t info;\n'
                '    memset(&info, 0, sizeof(info));\n'
                '    int rrc = bs_host_resolve_capability(h, BS_CAP_DOMAIN_FEATURE, "feature.oot_hello", &info);\n'
                '    int ok = (rc == BS_FORGE_OK && loaded == 1u && rrc == BS_FORGE_OK && info.service_ptr != NULL && strcmp(info.provider_name, "oot.hello.1.0") == 0);\n'
                '    bs_host_destroy(h);\n'
                '    return ok ? 0 : 4;\n'
                '}\n'
            )
        with open(os.path.join(tmp, "Makefile"), "w", encoding="utf-8") as f:
            f.write(
                f"BLACKSMITH_SDK := {sdk_spaced}\n"
                "_BS_SP := $(subst ,, )\n"
                "include $(subst $(_BS_SP),\\$(_BS_SP),$(BLACKSMITH_SDK))/share/blacksmith-sdk.mk\n"
                "all: Patrons/hello.patron host_probe\n"
                "hello_core.o: hello_core.c\n"
                "\t$(BS_CC) $(BS_PATRON_CFLAGS) -c \"$<\" -o $@\n"
                "p_entry_hello.o: $(BS_SDK_ENTRY_C_MK)\n"
                "\t$(BS_CC) $(BS_PATRON_CFLAGS) -DBS_PATRON_ENTRY_FN=p_hello_get_contract_v1 "
                "-DBS_PATRON_META_STEM='\"hello\"' -DBS_PATRON_META_TITLE='\"Out-of-Tree Hello Patron\"' -c \"$<\" -o $@\n"
                "hello.bin: hello_core.o p_entry_hello.o $(BS_SDK_HOST_LIB_MK)\n"
                "\t$(BS_CC) $(BS_PATRON_LDFLAGS) -o $@ hello_core.o p_entry_hello.o \"$(BS_SDK_HOST_LIB)\"\n"
                "Patrons/hello.patron: hello.bin\n"
                "\t\"$(BS_SDK_PACK)\" --name hello --bin hello.bin --out $@ "
                "--title 'Out-of-Tree Hello Patron' --version 0.1.0.0 --provides feature.oot_hello\n"
                "host_probe: host_probe.c $(BS_SDK_HOST_LIB_MK)\n"
                "\t$(BS_CC) $(BS_HOST_CFLAGS) \"$<\" $(BS_HOST_LDFLAGS) -o $@\n"
            )
        bld = run_cmd(["make", "-C", tmp, "all"], env=clean_env)
        if bld.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit F: out-of-tree .patron SDK build failed:\n{bld.stdout}\n{bld.stderr}")

        bundle_path = os.path.join(patrons_dir, "hello.patron")
        bundle_bin = os.path.join(bundle_path, "Contents", "MacOS", "hello")
        hv = run_cmd(["otool", "-hv", bundle_bin])
        if hv.returncode != 0 or "BUNDLE" not in hv.stdout:
            sys.exit(f"[FAIL] SDK Audit F: {bundle_bin} is not Mach-O MH_BUNDLE:\n{hv.stdout}")
        exp = run_cmd(["nm", "-gU", bundle_bin])
        syms = [ln.split()[-1] for ln in exp.stdout.splitlines() if len(ln.split()) >= 3]
        if syms != ["_bs_forge_plugin_get_abi_v1"]:
            sys.exit(f"[FAIL] SDK Audit F: unexpected exports on OOT .patron: {syms}")
        cs = run_cmd(["codesign", "--verify", "--deep", "--strict", bundle_path])
        if cs.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit F: codesign verify failed on OOT .patron:\n{cs.stderr}")
        ot = run_cmd(["otool", "-L", bundle_bin])
        if ot.returncode != 0:
            sys.exit(f"[FAIL] SDK Audit F: otool -L failed on {bundle_bin}")
        deps = [ln.strip().split()[0] for ln in ot.stdout.splitlines()[1:] if ln.strip()]
        if "@rpath/blacksmith.bsmith" not in deps:
            sys.exit(f"[FAIL] SDK Audit F: OOT .patron missing @rpath/blacksmith.bsmith dep: {deps}")
        for dep in deps:
            if dep.endswith(".dylib") and not dep.startswith(("/System/", "/usr/lib/")):
                sys.exit(f"[FAIL] SDK Audit F: legacy non-system .dylib dep in OOT .patron: {dep}")

        if not no_gpu:
            run_env = dict(clean_env)
            run_env["MTL_DEBUG_LAYER"] = "1"
            prb = run_cmd([os.path.join(tmp, "host_probe"), patrons_dir], env=run_env)
            if prb.returncode != 0:
                sys.exit(f"[FAIL] SDK Audit F: OOT .patron host load failed (rc={prb.returncode}):\n{prb.stdout}\n{prb.stderr}")
            if "Metal API Validation" in prb.stderr and "error" in prb.stderr.lower():
                sys.exit(f"[FAIL] SDK Audit F: Metal validation error on OOT .patron:\n{prb.stderr}")


def run_self_test():
    live = {"bs_host_create", "BS_FORGE_OK"}
    if not verify_docs_text("docs/ARCHITECTURE.md", "Calls `bs_nonexistent_api_fn`.", live):
        sys.exit("[FAIL] SDK Audit self-test: failed to catch stale backticked API symbol")
    if not verify_docs_text("docs/ARCHITECTURE.md", "See [ghost](NO_SUCH_DOC.md).", live):
        sys.exit("[FAIL] SDK Audit self-test: failed to catch broken relative doc link")
    if not verify_docs_text("docs/ARCHITECTURE.md", "Uses legacy DirectAIR compiler.", live):
        sys.exit("[FAIL] SDK Audit self-test: failed to catch retired name")
    if not verify_docs_text("docs/ARCHITECTURE.md", f"Calls {'bs_' + 'c2_start'}().", live):
        sys.exit("[FAIL] SDK Audit self-test: failed to catch retired bs_c2 symbol")
    good = verify_docs_text("docs/ARCHITECTURE.md", "Uses `bs_host_create` (`BS_FORGE_OK`).", live)
    if good:
        sys.exit(f"[FAIL] SDK Audit self-test: false positive on valid doc text: {good}")
    print("[PASS] SDK Audit self-test verified (stale symbol + broken link + retired name, 0 false positives)")


def main():
    if "--self-test" in sys.argv:
        run_self_test()
        return
    no_gpu = "--no-gpu" in sys.argv
    check_zero_contamination()
    check_dylib_deps_and_versions()
    nhdrs, nhpps = check_sdk_headers_and_tools()
    ndocs = check_docs()
    nex = check_examples(no_gpu=no_gpu)
    check_oot_patron_sdk_build(no_gpu=no_gpu)
    gpu_note = "build/link/sign only (--no-gpu CI VM)" if no_gpu else "under MTL_DEBUG_LAYER=1"
    print(
        f"[PASS] Blacksmith SDK Audit verified "
        f"(0 contamination, system-only dylibs, {nhdrs} C23 + {nhpps} C++20 headers, "
        f"{ndocs} zero-rot guides, {nex}/{nex} examples + /tmp .patron MH_BUNDLE {gpu_note})"
    )


if __name__ == "__main__":
    main()
