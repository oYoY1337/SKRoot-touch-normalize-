// SKRoot Pro 内核模块 v1.5.0：外接 USB HID 触摸屏深度伪装 / 归一化
// 目标：外接 222A:0001 触摸屏在内核 input_dev 身份与输入能力位图上对齐内置 touchpanel，
//       同时对用户态 USB 枚举（UsbManager / usbfs）隐藏该 USB 设备，触摸数据仍经 usbhid -> input -> InputReader 正常上报。
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <vector>
#include <string>
#include "kernel_module_kit_umbrella.h"

using namespace asmjit;
using namespace asmjit::a64;

#ifndef TOUCH_TARGET_VID
#define TOUCH_TARGET_VID 0x222a
#endif
#ifndef TOUCH_TARGET_PID
#define TOUCH_TARGET_PID 0x0001
#endif
#ifndef TOUCH_NORM_HIDE_USB
#define TOUCH_NORM_HIDE_USB 1          // 默认开启：对 UsbManager/usbfs 隐藏目标 USB 设备节点
#endif
#ifndef TOUCH_NORM_MERGE_ABS
#define TOUCH_NORM_MERGE_ABS 0         // 默认 0：不改 absbit/absinfo，保留外接自身坐标缩放（v1.2.1 实测稳定）
#endif
#ifndef TOUCH_NORM_STRIP_BUILTIN
#define TOUCH_NORM_STRIP_BUILTIN 0     // 设为 1 才清空内置屏触摸位图使 InputReader 忽略内置屏（原屏手指触摸将失效）
#endif
#ifndef TOUCH_NORM_FILE_LOG
#define TOUCH_NORM_FILE_LOG 0          // 设为 1 才写 /data/local/tmp/touch_normalize.log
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
static uint32_t off_i_ino = 0;
static uint64_t g_builtin_dev = 0, g_builtin_name = 0, g_builtin_phys = 0, g_builtin_uniq = 0;
static InputId g_builtin_id = {};
static bool g_input_hook_installed = false;

static uint64_t g_usb_ino_kaddr = 0;   // 内核共享缓冲: [u32 count][u32 pad][u64 ino...]
static kernel_module::HookHandle g_filldir64_hook = nullptr, g_filldir_hook = nullptr, g_usbopen_hook = nullptr;
static bool g_filldir_hooked = false;

static const uint32_t SZ_BITMAP_8   = 8;
static const uint32_t SZ_KEYBIT     = 96;
static const uint32_t SZ_ABSINFO    = 64 * 24;
static const int     MAX_HIDE_INO   = 8;

static void log_line(const char *fmt, ...)
{
    char buf[512];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    printf("%s", buf);
#if TOUCH_NORM_FILE_LOG
    FILE *f = fopen("/data/local/tmp/touch_normalize.log", "a");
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

// 安全合并 absbit/absinfo：bitmask 向内置看齐，外接原本已有的轴保留自身 absinfo（尤其 min/max 不破坏坐标缩放），
// 新增位图位则从内置复制已初始化的 absinfo。
static void merge_abs_safe(uint64_t builtin_dev, uint64_t ext_dev)
{
    if (!off_absbit || !off_absinfo) return;
    uint64_t bmask = 0, emask = 0;
    if (!rd(builtin_dev + off_absbit, &bmask, 8)) return;
    if (!rd(ext_dev + off_absbit, &emask, 8)) return;
    uint8_t merged[SZ_ABSINFO];
    if (!rd(ext_dev + off_absinfo, merged, SZ_ABSINFO)) return;
    for (int i = 0; i < 64; i++) {
        uint64_t bit = (1ULL << i);
        if ((bmask & bit) && !(emask & bit)) {
            // 新增的轴：从内置复制完整 absinfo
            if (!rd(builtin_dev + off_absinfo + (uint32_t)i * 24, merged + i * 24, 24)) return;
        }
    }
    kernel_module::write_kernel_mem(ext_dev + off_absinfo, merged, SZ_ABSINFO);
    kernel_module::write_kernel_mem(ext_dev + off_absbit, &bmask, 8);
}

static bool resolve_offsets(void)
{
    KModErr e;
    e = kernel_module::btf_resolve_member_offset("input_dev", "id", off_id);
    if (!is_ok(e)) { log_line("btf input_dev.id failed: %s\n", to_string(e).c_str()); return false; }
    e = kernel_module::btf_resolve_member_offset("input_dev", "node", off_node);
    if (!is_ok(e)) return false;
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
        // ok
    } else {
        off_evbit = 0;
    }
    kernel_module::btf_resolve_member_offset("input_dev", "relbit", off_relbit);
    if (!is_ok(kernel_module::btf_resolve_member_offset("input_dev", "absbit", off_absbit))) off_absbit = 0;
    if (!is_ok(kernel_module::btf_resolve_member_offset("input_dev", "absinfo", off_absinfo))) off_absinfo = 0;
    if (!is_ok(kernel_module::btf_resolve_member_offset("inode", "i_ino", off_i_ino))) off_i_ino = 0;
    return true;
}

#if TOUCH_NORM_STRIP_BUILTIN
static void strip_builtin_for_inputreader(uint64_t builtin_dev)
{
    static bool done = false;
    if (done) return;
    uint8_t zeros[SZ_KEYBIT];
    memset(zeros, 0, sizeof(zeros));
    bool ok = true;
    if (off_evbit)  ok &= (kernel_module::write_kernel_mem(builtin_dev + off_evbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (off_keybit) ok &= (kernel_module::write_kernel_mem(builtin_dev + off_keybit, zeros, SZ_KEYBIT) == KModErr::OK);
    if (off_mscbit) ok &= (kernel_module::write_kernel_mem(builtin_dev + off_mscbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (off_absbit) ok &= (kernel_module::write_kernel_mem(builtin_dev + off_absbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (off_relbit) ok &= (kernel_module::write_kernel_mem(builtin_dev + off_relbit, zeros, SZ_BITMAP_8) == KModErr::OK);
    if (ok) { done = true; log_line("builtin touch stripped from InputReader\n"); }
}
#endif

static int try_patch(bool dump)
{
    uint64_t head = 0;
    KModErr e = kernel_module::kallsyms_lookup_name("input_dev_list", head);
    if (!is_ok(e) || !head) return 3;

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

        if (ok && strcmp(name, "touchpanel") == 0) {
            builtin_dev = dev; builtin_id = id;
            builtin_name = namep; builtin_phys = physp; builtin_uniq = uniqp;
        }
        if (ok && id.bustype == 0x0003 && id.vendor == TOUCH_TARGET_VID && id.product == TOUCH_TARGET_PID) {
            if (ext_cnt < 8) ext_list[ext_cnt++] = dev;
        }
        uint64_t n2 = 0;
        if (!rd64(next, n2)) break;
        next = n2;
    }

    if (!builtin_dev) return 4;
    if (!ext_cnt) return 5;

    g_builtin_dev = builtin_dev; g_builtin_id = builtin_id;
    g_builtin_name = builtin_name; g_builtin_phys = builtin_phys; g_builtin_uniq = builtin_uniq;

    for (int j = 0; j < ext_cnt; j++) {
        uint64_t ext_dev = ext_list[j];
        kernel_module::write_kernel_mem(ext_dev + off_id, &builtin_id, sizeof(builtin_id));
        if (builtin_name) kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_name, builtin_name);
        if (builtin_phys) kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_phys, builtin_phys);
        kernel_module::write_kernel_rw_mem_atomic64(ext_dev + off_uniq, builtin_uniq);
        if (off_evbit) {
            copy_kernel_mem(builtin_dev + off_propbit, ext_dev + off_propbit, SZ_BITMAP_8);
            copy_kernel_mem(builtin_dev + off_evbit,   ext_dev + off_evbit,   SZ_BITMAP_8);
            copy_kernel_mem(builtin_dev + off_keybit,  ext_dev + off_keybit,  SZ_KEYBIT);
            copy_kernel_mem(builtin_dev + off_mscbit,  ext_dev + off_mscbit,  SZ_BITMAP_8);
        }
#if TOUCH_NORM_MERGE_ABS
        merge_abs_safe(builtin_dev, ext_dev);
#endif
    }
    if (dump) log_line("PATCH ok: %d external input_dev(s) normalized\n", ext_cnt);

#if TOUCH_NORM_STRIP_BUILTIN
    strip_builtin_for_inputreader(builtin_dev);
#endif
    return 0;
}

// ---------------- input_register_device 前置钩子 ----------------
static std::vector<uint8_t> build_input_register_hook(void)
{
    aarch64_asm_ctx ctx = init_aarch64_asm();
    auto a = ctx.assembler();
    if (!a) return {};
    kernel_module::arm64_before_hook_start(a);
    Label skip = a->newLabel();
    a->cbz(x0, skip);
    a->ldr(w1, ptr(x0, (int32_t)off_id));
    aarch64_asm_mov_w(a, w2, (TOUCH_TARGET_VID << 16) | 0x0003u); // w32 低半为 bustype, 高半为 vendor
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
    }

    a->bind(skip);
    kernel_module::arm64_before_hook_end(a, true);
    return aarch64_asm_to_bytes(a);
}

static bool install_input_register_hook(void)
{
    if (g_input_hook_installed) return true;
    if (!g_builtin_dev) return false;
    uint64_t sym = 0;
    KModErr e = kernel_module::kallsyms_lookup_name("input_register_device", sym);
    if (!is_ok(e) || !sym) return false;
    auto bytes = build_input_register_hook();
    if (bytes.empty()) return false;
    e = kernel_module::install_kernel_function_before_hook(sym, bytes);
    log_line("input_register_device hook: %s\n", to_string(e).c_str());
    g_input_hook_installed = is_ok(e);
    return g_input_hook_installed;
}

// ---------------- USB 节点隐藏（UsbManager / usbfs 枚举不可见） ----------------
// 生成一段遍历内核 ino 列表并与 x11 比较的代码；命中跳 L_hit。
static void emit_check_ino_in_list(asmjit::a64::Assembler* a, Label L_hit, Label L_miss)
{
    aarch64_asm_mov_x(a, x9, g_usb_ino_kaddr);
    a->ldr(w10, ptr(x9));          // count
    a->cbz(w10, L_miss);
    a->add(x12, x9, 8);            // ino 数组首地址
    Label L_loop = a->newLabel();
    a->bind(L_loop);
    a->ldr(x13, ptr(x12));
    a->cmp(x11, x13);
    a->b(CondCode::kEQ, L_hit);
    a->add(x12, x12, 8);
    a->sub(w10, w10, 1);
    a->cbnz(w10, L_loop);
    a->b(L_miss);
}

static bool install_filldir_ino_hook(const char* sym, bool legacy_int, kernel_module::HookHandle* out)
{
    uint64_t kaddr = 0;
    if (is_failed(kernel_module::kallsyms_lookup_name(sym, kaddr)) || !kaddr) return false;

    aarch64_asm_ctx ctx = init_aarch64_asm();
    auto a = ctx.assembler();
    if (!a) return false;
    Label L_hit = a->newLabel(), L_miss = a->newLabel();

    kernel_module::arm64_before_hook_start(a);
    a->mov(x11, x4);               // filldir64/filldir 第 5 个参数 x4 = ino
    emit_check_ino_in_list(a, L_hit, L_miss);
    a->bind(L_hit);
    if (legacy_int) {
        a->mov(x0, xzr);
    } else if (kernel_module::is_kernel_version_less("6.1.0")) {
        a->mov(x0, xzr);
    } else {
        a->mov(x0, Imm(1));        // 6.1+ filldir64：返回 1 继续下一项（0 会终止整个目录遍历）
    }
    kernel_module::arm64_before_hook_end(a, false);
    a->bind(L_miss);
    kernel_module::arm64_before_hook_end(a, true);

    KModErr e = kernel_module::install_kernel_function_before_hook(kaddr, aarch64_asm_to_bytes(a), out);
    log_line("%s ino-hide hook: %s\n", sym, to_string(e).c_str());
    return is_ok(e);
}

static bool install_usbdev_open_hook(void)
{
    if (!off_i_ino) { log_line("usbdev_open hook skipped: inode.i_ino unresolved\n"); return false; }
    uint64_t kaddr = 0;
    if (is_failed(kernel_module::kallsyms_lookup_name("usbdev_open", kaddr)) || !kaddr) {
        log_line("usbdev_open symbol not found, rely on filldir hide only\n");
        return false;
    }
    aarch64_asm_ctx ctx = init_aarch64_asm();
    auto a = ctx.assembler();
    if (!a) return false;
    Label L_hit = a->newLabel(), L_miss = a->newLabel();

    kernel_module::arm64_before_hook_start(a);
    a->cbz(x0, L_miss);
    a->ldr(x11, ptr(x0, (int32_t)off_i_ino));   // inode->i_ino
    emit_check_ino_in_list(a, L_hit, L_miss);
    a->bind(L_hit);
    aarch64_asm_mov_w(a, w0, 0xfffffffeu);      // -ENOENT：打开该 USB 设备节点直接失败
    kernel_module::arm64_before_hook_end(a, false);
    a->bind(L_miss);
    kernel_module::arm64_before_hook_end(a, true);

    KModErr e = kernel_module::install_kernel_function_before_hook(kaddr, aarch64_asm_to_bytes(a), &g_usbopen_hook);
    log_line("usbdev_open block hook: %s\n", to_string(e).c_str());
    return is_ok(e);
}

static std::string read_small_file(const std::string& p)
{
    FILE* f = fopen(p.c_str(), "re");
    if (!f) return "";
    char buf[64] = {0};
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r' || buf[n-1] == ' ')) buf[--n] = 0;
    return std::string(buf, n);
}

static void refresh_hidden_usb_inos(void)
{
    if (!g_usb_ino_kaddr) return;
    std::vector<uint64_t> inos;
    DIR* d = opendir("/sys/bus/usb/devices");
    if (d) {
        struct dirent* de;
        while ((de = readdir(d)) != nullptr && inos.size() < MAX_HIDE_INO) {
            if (de->d_name[0] == '.') continue;
            std::string base = std::string("/sys/bus/usb/devices/") + de->d_name + "/";
            std::string vid = read_small_file(base + "idVendor");
            std::string pid = read_small_file(base + "idProduct");
            if (vid.size() != 4 || pid.size() != 4) continue;
            unsigned v = (unsigned)strtoul(vid.c_str(), nullptr, 16);
            unsigned p = (unsigned)strtoul(pid.c_str(), nullptr, 16);
            if (v != TOUCH_TARGET_VID || p != TOUCH_TARGET_PID) continue;
            std::string bnum = read_small_file(base + "busnum");
            std::string dnum = read_small_file(base + "devnum");
            if (bnum.empty() || dnum.empty()) continue;
            char devpath[128];
            snprintf(devpath, sizeof(devpath), "/dev/bus/usb/%03d/%03d", atoi(bnum.c_str()), atoi(dnum.c_str()));
            struct stat st{};
            if (stat(devpath, &st) == 0 && st.st_ino != 0) inos.push_back((uint64_t)st.st_ino);
        }
        closedir(d);
    }
    uint32_t cnt = (uint32_t)inos.size();
    uint8_t buf[8 + MAX_HIDE_INO * 8];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, &cnt, 4);
    if (cnt) memcpy(buf + 8, inos.data(), cnt * 8);
    kernel_module::write_kernel_mem(g_usb_ino_kaddr, buf, sizeof(buf));
}

static bool install_usb_hide_hooks(void)
{
#if !TOUCH_NORM_HIDE_USB
    return false;
#else
    KModErr e = kernel_module::alloc_kernel_mem(8 + MAX_HIDE_INO * 8, g_usb_ino_kaddr);
    if (is_failed(e) || !g_usb_ino_kaddr) {
        log_line("alloc_kernel_mem for usb hide failed: %s\n", to_string(e).c_str());
        g_usb_ino_kaddr = 0;
        return false;
    }
    refresh_hidden_usb_inos();
    bool ok64 = install_filldir_ino_hook("filldir64", false, &g_filldir64_hook);
    bool ok32 = install_filldir_ino_hook("filldir", true, &g_filldir_hook);
    bool oko  = install_usbdev_open_hook();
    g_filldir_hooked = ok64 || ok32;
    log_line("usb hide summary: filldir=%d usbdev_open=%d\n", g_filldir_hooked ? 1 : 0, oko ? 1 : 0);
    return g_filldir_hooked || oko;
#endif
}

int skroot_module_main(const char *root_key, const char *module_private_dir)
{
    (void)root_key; (void)module_private_dir;
    remove("/data/local/tmp/touch_normalize.log");
    log_line("[touch_normalize v1.5.0] start\n");
    if (!resolve_offsets()) return 1;
    install_usb_hide_hooks();
    int rc = try_patch(true);
    log_line("first scan rc=%d\n", rc);
    install_input_register_hook();

    pid_t child = fork();
    if (child == 0) {
        int last = rc;
        for (int i = 0; i < 3000; i++) {
            usleep(200 * 1000);
            // 每秒刷新一次目标 USB devnode 的 inode（兼容模块启动后才枚举完成的情况）
            if (g_usb_ino_kaddr && (i % 5) == 0) refresh_hidden_usb_inos();
            int r = try_patch(false);
            if (r == 0 && last != 0) {
                install_input_register_hook();
                log_line("hotplug patch ok iter=%d\n", i);
            }
            last = r;
        }
        _exit(0);
    }
    return 0;
}

SKROOT_MODULE_NAME("触屏身份归一化")
SKROOT_MODULE_VERSION("1.5.0")
SKROOT_MODULE_DESC("外接 USB 触摸屏深度归一化：input_dev 身份与位图对齐内置 touchpanel，并对 UsbManager/usbfs 隐藏目标 USB 节点（触摸仍正常上报）")
SKROOT_MODULE_AUTHOR("deepseek")
SKROOT_MODULE_ID32("7c3b2d9e4f5a6b7c8d9e0f1a2b3c4d5e")