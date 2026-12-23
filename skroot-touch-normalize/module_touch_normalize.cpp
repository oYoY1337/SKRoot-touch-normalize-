// SKRoot Pro 内核模块 v1.4.0：把外接 USB HID 触摸屏（默认 VID:PID 222A:0001）的
// input_dev 身份归一化为手机内置 touchpanel 的身份。
// 相对 v1.3.0 的改进：
//  1) 新增 absbit 与完整 absinfo 数组复制（含 input_register_device 前置钩子），对齐 ABS= 位图与各轴范围/分辨率；
//  2) 修复只修改最后一个匹配设备的问题：遍历所有匹配的 input_dev 并全部归一化；
//  3) 默认不再向 /data/local/tmp 写调试日志，并清理旧版本遗留的 touch_normalize.log（可用宏开启）；
//  4) 新增可选 TOUCH_NORM_STRIP_BUILTIN 开关（默认 0 关闭）：开启后在内置屏与已归一化外接屏同时存在时，
//     清空内置 touchpanel 的 evbit/keybit/absbit/relbit，使 InputReader 忽略内置屏、
//     让 InputManager.getInputDeviceIds() 只返回一个触摸设备（代价：原屏手指触摸不再作为触摸输入）。
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <unistd.h>
#include <vector>
#include "kernel_module_kit_umbrella.h"

using namespace asmjit;
using namespace asmjit::a64;

#ifndef TOUCH_NORM_STRIP_BUILTIN
#define TOUCH_NORM_STRIP_BUILTIN 0   // 设为 1 才会隐藏内置触摸能力（原屏手指触摸将由外接板替代）
#endif
#ifndef TOUCH_NORM_FILE_LOG
#define TOUCH_NORM_FILE_LOG 0        // 设为 1 才写 /data/local/tmp/touch_normalize.log
#endif

struct InputId {
    uint16_t bustype;
    uint16_t vendor;
    uint16_t product;
    uint16_t version;
};

static uint32_t off_id = 0, off_node = 0, off_name = 0, off_phys = 0, off_uniq = 0;
static uint32_t off_propbit = 0, off_evbit = 0, off_keybit = 0, off_mscbit = 0, off_relbit = 0;
static uint32_t off_absbit = 0, off_absinfo = 0;
static uint64_t g_builtin_dev = 0, g_builtin_name = 0, g_builtin_phys = 0, g_builtin_uniq = 0;
static InputId g_builtin_id = {};
static bool g_hook_installed = false;
static const char *LOGPATH = "/data/local/tmp/touch_normalize.log";

// arm64 / Linux UAPI：KEY_CNT=0x300 -> 96B, EV/ABS/MSC/REL/PROP_CNT <= 0x40 -> 各 8B, ABS_CNT=0x40, sizeof(input_absinfo)=24B
static const uint32_t SZ_BITMAP_8   = 8;
static const uint32_t SZ_KEYBIT     = 96;
static const uint32_t SZ_ABSINFO    = 64 * 24;   // 1536 字节

static void log_line(const char *fmt, ...)
{
    char buf[512];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    printf("%s", buf);
#if TOUCH_NORM_FILE_LOG
    FILE *f = fopen(LOGPATH, "a");
    if (f) { fputs(buf, f); fclose(f); }
#endif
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

    if (is_ok(kernel_module::btf_resolve_member_offset("input_dev", "propbit", off_propbit)) &&
        is_ok(kernel_module::btf_resolve_member_offset("input_dev", "evbit", off_evbit)) &&
        is_ok(kernel_module::btf_resolve_member_offset("input_dev", "keybit", off_keybit)) &&
        is_ok(kernel_module::btf_resolve_member_offset("input_dev", "mscbit", off_mscbit))) {
        log_line("cap offsets ok: prop=%u ev=%u key=%u msc=%u\n", off_propbit, off_evbit, off_keybit, off_mscbit);
    } else {
        off_evbit = 0;
        log_line("cap offsets unresolved, capability copy skipped\n");
    }
    kernel_module::btf_resolve_member_offset("input_dev", "relbit", off_relbit);
    if (!is_ok(kernel_module::btf_resolve_member_offset("input_dev", "absbit", off_absbit))) off_absbit = 0;
    if (!is_ok(kernel_module::btf_resolve_member_offset("input_dev", "absinfo", off_absinfo))) off_absinfo = 0;
    log_line("absbit=%u absinfo=%u relbit=%u\n", off_absbit, off_absinfo, off_relbit);
    return true;
}

static bool copy_kernel_mem(uint64_t src, uint64_t dst, uint32_t size)
{
    uint8_t buf[256];
    uint32_t done = 0;
    while (done < size) {
        uint32_t chunk = (size - done) > sizeof(buf) ? (uint32_t)sizeof(buf) : (size - done);
        if (!rd(src + done, buf, chunk)) return false;
        if (kernel_module::write_kernel_mem(dst + done, buf, chunk) != KModErr::OK) return false;
        done += chunk;
    }
    return true;
}

static void patch_caps(uint64_t builtin_dev, uint64_t ext_dev)
{
    if (!off_evbit) return;
    copy_kernel_mem(builtin_dev + off_propbit, ext_dev + off_propbit, SZ_BITMAP_8);
    copy_kernel_mem(builtin_dev + off_evbit,   ext_dev + off_evbit,   SZ_BITMAP_8);
    copy_kernel_mem(builtin_dev + off_keybit,  ext_dev + off_keybit,  SZ_KEYBIT);
    copy_kernel_mem(builtin_dev + off_mscbit,  ext_dev + off_mscbit,  SZ_BITMAP_8);
    if (off_absbit) {
        copy_kernel_mem(builtin_dev + off_absbit, ext_dev + off_absbit, SZ_BITMAP_8);
    }
    if (off_absinfo) {
        // 先复制完整 absinfo（含 min/max/fuzz/flat/resolution）再让 absbit 生效，避免半初始化状态
        copy_kernel_mem(builtin_dev + off_absinfo, ext_dev + off_absinfo, SZ_ABSINFO);
    }
}

#if TOUCH_NORM_STRIP_BUILTIN
static void strip_builtin_for_inputreader(uint64_t builtin_dev)
{
    static bool done = false;
    if (done) return;
    uint8_t zeros[SZ_KEYBIT];
    memset(zeros, 0, sizeof(zeros));
    bool ok = true;
    if (off_evbit)   ok &= (kernel_module::write_kernel_mem(builtin_dev + off_evbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (off_keybit)  ok &= (kernel_module::write_kernel_mem(builtin_dev + off_keybit, zeros, SZ_KEYBIT) == KModErr::OK);
    if (off_mscbit)  ok &= (kernel_module::write_kernel_mem(builtin_dev + off_mscbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (off_absbit)  ok &= (kernel_module::write_kernel_mem(builtin_dev + off_absbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (off_relbit)  ok &= (kernel_module::write_kernel_mem(builtin_dev + off_relbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (ok) { done = true; log_line("builtin touch stripped from InputReader (TOUCH_NORM_STRIP_BUILTIN=1)\n"); }
}
#endif

// 返回值：0 = 本次已处理，4 = 未找到内置屏，5 = 外接屏不在列表（或未找到）
static int try_patch(bool dump)
{
    uint64_t head = 0;
    KModErr e = kernel_module::kallsyms_lookup_name("input_dev_list", head);
    if (!is_ok(e) || !head) { if (dump) log_line("kallsyms input_dev_list failed: %s\n", to_string(e).c_str()); return 3; }

    uint64_t builtin_dev = 0;
    InputId builtin_id = {};
    uint64_t builtin_name = 0, builtin_phys = 0, builtin_uniq = 0;
    uint64_t ext_list[8] = {};
    int ext_cnt = 0;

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
        if (dump) log_line("dev[%d] %p name='%s' id=%04x:%04x:%04x:%04x\n", i, (void*)dev, name,
               id.bustype, id.vendor, id.product, id.version);

        if (ok && strcmp(name, "touchpanel") == 0) {
            builtin_dev = dev; builtin_id = id;
            builtin_name = namep; builtin_phys = physp; builtin_uniq = uniqp;
        }
        if (ok && id.bustype == 0x0003 && id.vendor == 0x222a && id.product == 0x0001) {
            // 已改成内置身份的不会再以 bustype=0x0003 命中；未命中的全部收集，最多 8 个
            if (ext_cnt < 8) ext_list[ext_cnt++] = dev;
        }
        uint64_t n2 = 0;
        if (!rd64(next, n2)) break;
        next = n2;
    }

    if (!builtin_dev) { if (dump) log_line("builtin 'touchpanel' not found\n"); return 4; }
    if (!ext_cnt) { if (dump) log_line("external 222a:0001 not present\n"); return 5; }

    // 记录内置屏身份供 input_register_device 前置钩子使用（只有拿到内置身份后才安装钩子）
    g_builtin_dev = builtin_dev; g_builtin_id = builtin_id;
    g_builtin_name = builtin_name; g_builtin_phys = builtin_phys; g_builtin_uniq = builtin_uniq;

    for (int j = 0; j < ext_cnt; j++) {
        uint64_t ext_dev = ext_list[j];
        kernel_module::write_kernel_mem(ext_dev + off_id, &builtin_id, sizeof(builtin_id));
        if (builtin_name) kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_name, builtin_name);
        if (builtin_phys) kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_phys, builtin_phys);
        kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_uniq, builtin_uniq);
        patch_caps(builtin_dev, ext_dev);
    }
    if (dump) log_line("PATCH ok: %d external device(s) normalized to builtin %p\n", ext_cnt, (void*)builtin_dev);

#if TOUCH_NORM_STRIP_BUILTIN
    strip_builtin_for_inputreader(builtin_dev);
#endif
    return 0;
}

// input_register_device 前置钩子：外接 222a:0001 注册前就地改身份/位图/absinfo
static std::vector<uint8_t> build_input_register_hook(void)
{
    aarch64_asm_ctx ctx = init_aarch64_asm();
    auto a = ctx.assembler();
    if (!a) return {};
    kernel_module::arm64_before_hook_start(a);
    Label skip = a->newLabel();
    a->cbz(x0, skip);
    a->ldr(w1, ptr(x0, (int32_t)off_id));
    aarch64_asm_mov_w(a, w2, 0x222a0003u);   // 低 16 位 bustype=0x0003(USB)，高 16 位 vendor=0x222a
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
        aarch64_asm_mov_x(a, x3, g_builtin_dev);
        auto copy8 = [&](uint32_t off) {
            a->ldr(x2, ptr(x3, (int32_t)off));
            a->str(x2, ptr(x0, (int32_t)off));
        };
        copy8(off_propbit);
        copy8(off_evbit);
        for (uint32_t i = 0; i < SZ_KEYBIT; i += 8) copy8(off_keybit + i);
        copy8(off_mscbit);
        if (off_absbit) copy8(off_absbit);
    }
    if (off_absinfo) {
        // x3 = 源 absinfo 起始地址, x4 = 目的 absinfo 起始地址；
        // 以相对基址 0/8/16... 偏移做 192 次 8 字节拷贝，保证指令都是单条 ldr/str（ARM64 内核普通内存支持非对齐访存）。
        aarch64_asm_mov_x(a, x3, g_builtin_dev + off_absinfo);
        aarch64_asm_mov_x(a, x4, off_absinfo);
        a->add(x4, x0, x4);
        for (uint32_t i = 0; i < SZ_ABSINFO; i += 8) {
            a->ldr(x2, ptr(x3, (int32_t)i));
            a->str(x2, ptr(x4, (int32_t)i));
        }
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
        log_line("kallsyms input_register_device failed: %s\n", to_string(e).c_str());
        return false;
    }
    auto bytes = build_input_register_hook();
    if (bytes.empty()) { log_line("build input_register hook shellcode failed\n"); return false; }
    e = kernel_module::install_kernel_function_before_hook(sym, bytes);
    log_line("install input_register_device hook shellcode=%zu bytes: %s\n", bytes.size(), to_string(e).c_str());
    g_hook_installed = is_ok(e);
    return g_hook_installed;
}

int skroot_module_main(const char *root_key, const char *module_private_dir)
{
    (void)root_key; (void)module_private_dir;
    remove(LOGPATH);   // 清理旧版本遗留的日志文件（即使开启新日志也从头开始）
    log_line("[touch_normalize v1.4.0] start (strip_builtin=%d)\n", TOUCH_NORM_STRIP_BUILTIN);
    if (!resolve_offsets()) return 1;
    int rc = try_patch(true);
    log_line("[touch_normalize] first scan rc=%d\n", rc);
    if (g_builtin_dev) install_register_hook();

    // 后台循环：处理开机后再插上的板子（每 200 ms 扫一次，约 10 分钟后退出）
    pid_t child = fork();
    if (child == 0) {
        int last = rc;
        for (int i = 0; i < 3000; i++) {
            usleep(200 * 1000);
            int r = try_patch(false);
            if (r == 0 && last != 0) {
                if (g_builtin_dev) install_register_hook();
                log_line("[touch_normalize] hotplug patch ok iter=%d\n", i);
            }
            last = r;
        }
        _exit(0);
    }
    return 0;
}

SKROOT_MODULE_NAME("触屏身份归一化")
SKROOT_MODULE_VERSION("1.4.0")
SKROOT_MODULE_DESC("内核级把外接 222A:0001 触摸屏 input_dev 身份与 ABS 位图/absinfo 对齐内置 touchpanel（全设备覆盖 + input_register_device 前置 Hook + 轮询兜底）")
SKROOT_MODULE_AUTHOR("deepseek")
SKROOT_MODULE_ID32("7c3b2d9e4f5a6b7c8d9e0f1a2b3c4d5e")