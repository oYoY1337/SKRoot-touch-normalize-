// SKRoot Pro kernel module: normalize the external ESP32-S3 touchscreen's
// input_dev identity to match the phone's built-in touchpanel.
//
// Runs early at boot (before Zygote/InputReader) and also keeps a tiny
// background loop so a later USB hot-plug gets the same patch.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <unistd.h>
#include <vector>
#include "kernel_module_kit_umbrella.h"

using namespace asmjit;
using namespace asmjit::a64;

struct InputId {
    uint16_t bustype;
    uint16_t vendor;
    uint16_t product;
    uint16_t version;
};

static uint32_t off_id = 0, off_node = 0, off_name = 0, off_phys = 0, off_uniq = 0;
static uint32_t off_propbit = 0, off_evbit = 0, off_keybit = 0, off_mscbit = 0;
static uint64_t g_builtin_dev = 0, g_builtin_name = 0, g_builtin_phys = 0, g_builtin_uniq = 0;
static InputId g_builtin_id = {};
static bool g_hook_installed = false;
static const char *LOGPATH = "/data/local/tmp/touch_normalize.log";

static void log_line(const char *fmt, ...)
{
    char buf[512];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    printf("%s", buf);
    FILE *f = fopen(LOGPATH, "a");
    if (f) { fputs(buf, f); fclose(f); }
}

static bool rd(uint64_t addr, void *buf, uint32_t n)
{
    return kernel_module::read_kernel_mem(addr, buf, n) == KModErr::OK;
}
static bool rd64(uint64_t addr, uint64_t &v) { return rd(addr, &v, sizeof(v)); }

static void read_cstr(uint64_t ptr, char *out, size_t cap)
{
    if (!ptr || !cap) { if (cap) out[0] = 0; return; }
    memset(out, 0, cap);
    kernel_module::read_kernel_mem(ptr, out, (uint32_t)(cap - 1));
    out[cap - 1] = 0;
}

static bool resolve_offsets(void)
{
    KModErr e;
    e = kernel_module::btf_resolve_member_offset("input_dev", "id", off_id);
    if (!is_ok(e)) { log_line("btf input_dev.id failed: %s\n", to_string(e).c_str()); return false; }
    e = kernel_module::btf_resolve_member_offset("input_dev", "node", off_node);
    if (!is_ok(e)) { log_line("btf input_dev.node failed: %s\n", to_string(e).c_str()); return false; }
    e = kernel_module::btf_resolve_member_offset("input_dev", "name", off_name);
    if (!is_ok(e)) return false;
    e = kernel_module::btf_resolve_member_offset("input_dev", "phys", off_phys);
    if (!is_ok(e)) return false;
    e = kernel_module::btf_resolve_member_offset("input_dev", "uniq", off_uniq);
    if (!is_ok(e)) return false;

    // 可选：能力位图。拿不到就跳过，不影响 name/id 归一化。
    if (is_ok(kernel_module::btf_resolve_member_offset("input_dev", "propbit", off_propbit)) &&
        is_ok(kernel_module::btf_resolve_member_offset("input_dev", "evbit", off_evbit)) &&
        is_ok(kernel_module::btf_resolve_member_offset("input_dev", "keybit", off_keybit)) &&
        is_ok(kernel_module::btf_resolve_member_offset("input_dev", "mscbit", off_mscbit))) {
        log_line("cap offsets: propbit=%u evbit=%u keybit=%u mscbit=%u\n",
                 off_propbit, off_evbit, off_keybit, off_mscbit);
    } else {
        off_evbit = 0; off_keybit = 0; off_mscbit = 0;
        log_line("cap offsets unresolved, capability copy skipped\n");
    }
    log_line("offsets: id=%u node=%u name=%u phys=%u uniq=%u\n", off_id, off_node, off_name, off_phys, off_uniq);
    return true;
}

static void copy_cap(uint64_t builtin_dev, uint64_t ext_dev, uint32_t off, uint32_t size, const char *name)
{
    if (!off || size > 128) return;
    uint8_t buf[128];
    if (!rd(builtin_dev + off, buf, size)) { log_line("cap %s read builtin failed\n", name); return; }
    KModErr e = kernel_module::write_kernel_mem(ext_dev + off, buf, size);
    log_line("cap %s (%u bytes): %s\n", name, size, to_string(e).c_str());
}

// 0 = patched now, 4 = builtin not found, 5 = external not present (already patched or unplugged)
static int try_patch(bool dump)
{
    uint64_t head = 0;
    KModErr e = kernel_module::kallsyms_lookup_name("input_dev_list", head);
    if (!is_ok(e) || !head) { log_line("kallsyms input_dev_list failed: %s (%p)\n", to_string(e).c_str(), (void*)head); return 3; }

    uint64_t builtin_dev = 0, ext_dev = 0;
    InputId builtin_id = {}, ext_id = {};
    uint64_t builtin_name = 0, builtin_phys = 0, builtin_uniq = 0;

    uint64_t next = 0;
    if (!rd64(head, next)) return 3;
    for (int i = 0; i < 256 && next && next != head; i++) {
        if (next < 0xffff000000000000ULL) break;
        uint64_t dev = next - off_node;
        InputId id = {};
        bool ok = rd(dev + off_id, &id, sizeof(id));
        uint64_t namep = 0, physp = 0, uniqp = 0;
        rd64(dev + off_name, namep); rd64(dev + off_phys, physp); rd64(dev + off_uniq, uniqp);
        char name[64]; read_cstr(namep, name, sizeof(name));
        if (dump) log_line("dev[%d] %p name='%s' id=%04x:%04x:%04x:%04x ok=%d\n", i, (void*)dev, name,
               id.bustype, id.vendor, id.product, id.version, ok ? 1 : 0);
        if (ok && strcmp(name, "touchpanel") == 0) {
            builtin_dev = dev; builtin_id = id;
            builtin_name = namep; builtin_phys = physp; builtin_uniq = uniqp;
            g_builtin_dev = builtin_dev; g_builtin_id = builtin_id;
            g_builtin_name = builtin_name; g_builtin_phys = builtin_phys; g_builtin_uniq = builtin_uniq;
        }
        if (ok && id.bustype == 0x0003 && id.vendor == 0x222a && id.product == 0x0001) {
            ext_dev = dev; ext_id = id;
        }
        uint64_t n2 = 0;
        if (!rd64(next, n2)) break;
        next = n2;
    }

    if (!builtin_dev) { if (dump) log_line("builtin 'touchpanel' not found\n"); return 4; }
    if (!ext_dev) { if (dump) log_line("external 222a:0001 not present\n"); return 5; }

    log_line("PATCH builtin=%p (%04x:%04x:%04x:%04x) <- external=%p (%04x:%04x:%04x:%04x)\n",
             (void*)builtin_dev, builtin_id.bustype, builtin_id.vendor, builtin_id.product, builtin_id.version,
             (void*)ext_dev, ext_id.bustype, ext_id.vendor, ext_id.product, ext_id.version);

    e = kernel_module::write_kernel_mem(ext_dev + off_id, &builtin_id, sizeof(builtin_id));
    log_line("write id: %s\n", to_string(e).c_str());
    if (builtin_name) { e = kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_name, builtin_name); log_line("write name ptr: %s\n", to_string(e).c_str()); }
    if (builtin_phys) { e = kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_phys, builtin_phys); log_line("write phys ptr: %s\n", to_string(e).c_str()); }
    e = kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_uniq, builtin_uniq);
    log_line("write uniq ptr: %s\n", to_string(e).c_str());

    // 让内核能力位图也向内置屏看齐：尤其 KEY 位图决定 InputReader 是否归类为
    // KEYBOARD（内置屏 Sources=KEYBOARD|TOUCHSCREEN），并去掉外接屏的 EV_MSC。
    // 位图大小按 Linux 6.6 UAPI：EV_CNT=0x20、KEY_CNT=0x300、ABS_CNT=0x40、
    // MSC_CNT=8、INPUT_PROP_CNT=0x20，各占 BITS_TO_LONGS 个 unsigned long（64 位）。
    // ABS 位图不复制：多出来的轴未初始化 absinfo，可能干扰触摸映射。
    if (off_evbit) {
        copy_cap(builtin_dev, ext_dev, off_propbit, 8, "propbit");
        copy_cap(builtin_dev, ext_dev, off_evbit, 8, "evbit");
        copy_cap(builtin_dev, ext_dev, off_keybit, 96, "keybit");
        copy_cap(builtin_dev, ext_dev, off_mscbit, 8, "mscbit");
    }
    return 0;
}

// 借鉴 TouchSpoof.kpm：在 input_register_device 入口（x0 = struct input_dev*）把
// 正在注册的 222a:0001 USB 触摸屏就地改成内置 touchpanel 的值，这样它第一次被
// InputReader 看见时就已经是内置身份，热插拔也不用等 200ms 轮询。
static std::vector<uint8_t> build_input_register_hook(void)
{
    aarch64_asm_ctx ctx = init_aarch64_asm();
    auto a = ctx.assembler();
    if (!a) return {};
    kernel_module::arm64_before_hook_start(a);
    Label skip = a->newLabel();
    a->cbz(x0, skip);
    a->ldr(w1, ptr(x0, (int32_t)off_id));
    aarch64_asm_mov_w(a, w2, 0x222a0003u);   // bus=USB(3), vendor=0x222a
    a->cmp(w1, w2);
    a->b(CondCode::kNE, skip);

    uint64_t id64 = (uint64_t)g_builtin_id.bustype
                  | ((uint64_t)g_builtin_id.vendor << 16)
                  | ((uint64_t)g_builtin_id.product << 32)
                  | ((uint64_t)g_builtin_id.version << 48);
    aarch64_asm_mov_x(a, x1, id64);
    a->str(x1, ptr(x0, (int32_t)off_id));
    if (g_builtin_name) {
        aarch64_asm_mov_x(a, x1, g_builtin_name);
        a->str(x1, ptr(x0, (int32_t)off_name));
    }
    if (g_builtin_phys) {
        aarch64_asm_mov_x(a, x1, g_builtin_phys);
        a->str(x1, ptr(x0, (int32_t)off_phys));
    }
    aarch64_asm_mov_x(a, x1, g_builtin_uniq);
    a->str(x1, ptr(x0, (int32_t)off_uniq));

    if (off_evbit) {
        aarch64_asm_mov_x(a, x1, g_builtin_dev);
        auto copy8 = [&](uint32_t off) {
            a->ldr(x2, ptr(x1, (int32_t)off));
            a->str(x2, ptr(x0, (int32_t)off));
        };
        copy8(off_propbit);
        copy8(off_evbit);
        for (uint32_t i = 0; i < 96; i += 8) copy8(off_keybit + i);
        copy8(off_mscbit);
    }

    a->bind(skip);
    kernel_module::arm64_before_hook_end(a, true);
    return aarch64_asm_to_bytes(a);
}

static bool install_register_hook(void)
{
    if (g_hook_installed) return true;
    uint64_t sym = 0;
    KModErr e = kernel_module::kallsyms_lookup_name("input_register_device", sym);
    if (!is_ok(e) || !sym) {
        log_line("kallsyms input_register_device failed: %s (%p)\n", to_string(e).c_str(), (void*)sym);
        return false;
    }
    auto bytes = build_input_register_hook();
    if (bytes.empty()) { log_line("build input_register hook shellcode failed\n"); return false; }
    e = kernel_module::install_kernel_function_before_hook(sym, bytes);
    log_line("install input_register_device hook @%p (%zu bytes): %s\n", (void*)sym, bytes.size(), to_string(e).c_str());
    g_hook_installed = is_ok(e);
    return g_hook_installed;
}

int skroot_module_main(const char *root_key, const char *module_private_dir)
{
    (void)root_key; (void)module_private_dir;
    log_line("[touch_normalize] start\n");
    if (!resolve_offsets()) return 1;
    int rc = try_patch(true);
    log_line("[touch_normalize] first scan rc=%d\n", rc);
    if (g_builtin_dev) install_register_hook();

    // 背景循环：处理开机后再插上的板子（每 200 ms 扫一次，约 10 分钟后退出）
    pid_t child = fork();
    if (child == 0) {
        int last = rc;
        for (int i = 0; i < 3000; i++) {
            usleep(200 * 1000);
            int r = try_patch(false);
            if (r == 0 && last != 0) log_line("[touch_normalize] hotplug patch ok iter=%d\n", i);
            last = r;
        }
        _exit(0);
    }
    return 0;
}

SKROOT_MODULE_NAME("触屏身份归一化")
SKROOT_MODULE_VERSION("1.3.0")
SKROOT_MODULE_DESC("内核级把外接 222A:0001 触摸屏的 input_dev 标识/名称/能力位图改成内置 touchpanel（开机早期 + input_register_device 前置 Hook + 轮询兜底）")
SKROOT_MODULE_AUTHOR("deep seek")
SKROOT_MODULE_ID32("7c3b2d9e4f5a6b7c8d9e0f1a2b3c4d5e")
