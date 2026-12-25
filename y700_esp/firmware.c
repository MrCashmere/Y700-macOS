// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host-only adapters for the local firmware reader. No image code is executed.
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../y700-macos/firmware/boot-manager/BootHandoff.h"
#define DARWIN_IDENTITY_HOST_TEST
#include "../y700-macos/boot/darwin/DarwinBundle.c"
#include "../y700-macos/boot/darwin/ErhaiMemoryFdt.h"

typedef uint8_t diag_u8;
typedef uint32_t diag_u32;
typedef int EFI_STATUS;
#define STATIC static
#define CONST const
#define AsciiStrCmp strcmp
#define ALIGN_VALUE(v,n) (((v)+((n)-1)) & ~((UINTN)((n)-1)))
#define EFI_ERROR(s) ((s) != 0)
enum { EFI_SUCCESS, EFI_UNSUPPORTED, EFI_LOAD_ERROR, EFI_BAD_BUFFER_SIZE, EFI_END_OF_FILE,
       EFI_COMPROMISED_DATA, EFI_OUT_OF_RESOURCES, EFI_DEVICE_ERROR };
#define SIZE_1MB (1U << 20)
#define SIZE_2MB (2U << 20)
#define SIZE_32MB (32U << 20)
#define SIZE_256MB (256U << 20)
#define MAX_UINTN SIZE_MAX
#define MAX_UINT64 UINT64_MAX
#define EFI_PAGE_MASK 4095U
#define EFI_SIZE_TO_PAGES(n) (((n) + EFI_PAGE_MASK) >> 12)
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define ScanMem8(p,n,v) memchr(p,v,n)
#define AllocatePages(n) malloc((n) * 4096U)
#define FreePages(p,n) free(p)
static UINT32 ReadUnaligned32(const void *p) { UINT32 v; memcpy(&v,p,4); return v; }
static UINT64 ReadUnaligned64(const void *p) { UINT64 v; memcpy(&v,p,8); return v; }
static UINT64 counter(void) { return 0; }
static UINT64 frequency(void) { return 1; }
static int DarwinPingWatchdog(void) { return 0; }
struct mailbox;
static void FileMark(struct mailbox *m, const char *s, UINT64 v) { (void)m; (void)s; (void)v; }

typedef struct file EFI_FILE_PROTOCOL;
struct file {
    FILE *stream;
    int (*SetPosition)(EFI_FILE_PROTOCOL *, UINT64);
    int (*GetPosition)(EFI_FILE_PROTOCOL *, UINT64 *);
    int (*Read)(EFI_FILE_PROTOCOL *, UINTN *, void *);
};
static int seekFile(EFI_FILE_PROTOCOL *f, UINT64 pos) {
    return fseek(f->stream, 0, pos == UINT64_MAX ? SEEK_END : SEEK_SET);
}
static int tellFile(EFI_FILE_PROTOCOL *f, UINT64 *pos) {
    long n = ftell(f->stream);
    *pos = (UINT64)n;
    return n < 0;
}
static int readFile(EFI_FILE_PROTOCOL *f, UINTN *n, void *p) {
    *n = fread(p,1,*n,f->stream);
    return ferror(f->stream);
}
static UINT64 mExpectedWindowSize;
#include "Readers.inc"

static EFI_STATUS validateTree(const struct boot_bundle *input) {
    // Check the loader's ADT edits and parsing against one synthetic DRAM bank.
    // No live firmware FDT or personal IDENTITY.BIN is consumed here.
    const struct em_memory_layout memLayout = {
        .banks = {{0x80000000ULL, 0x100000000ULL}}, .bank_count = 1,
        .dram_base = 0x80000000ULL, .dram_size = 0x80000000ULL, .main_span = 0x80000000ULL
    };
    UINTN tree_bytes = input->tree_bytes, tree_cap = tree_bytes + DARWIN_ADT_EXTRA_BYTES;
    UINT8 *tree = malloc(tree_cap);
    if (!tree) return EFI_OUT_OF_RESOURCES;
    EFI_STATUS status = EFI_SUCCESS;
#define checkpoint(box,msg) ((void)0)
#include "CheckTree.inc"
#undef checkpoint
    if ((input->seed_bytes && (!packed || seed == MAX_UINTN)) ||
        (input->trust_bytes && trust == MAX_UINTN)) status = EFI_COMPROMISED_DATA;
FailBeforeExit:
    free(tree);
    return status;
}

static const char *inspect(int folder, const char *name) {
    struct stat st;
    if (fstatat(folder,name,&st,AT_SYMLINK_NOFOLLOW)) {
        if (errno == ENOENT) return "missing";
        perror(name);
        exit(2);
    }
    if (!S_ISREG(st.st_mode) || st.st_size > (1LL<<30)) return "invalid";
    int fd = openat(folder,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if (fd < 0 || fstat(fd,&st) || !S_ISREG(st.st_mode)) { perror(name); exit(2); }
    EFI_FILE_PROTOCOL f = {fdopen(fd,"rb"), seekFile, tellFile, readFile};
    if (!f.stream) { perror(name); exit(2); }
    const struct boot_bundle *bundle = NULL;
    KERNEL kernel;
    UINTN pages = 0;
    int ok = !ReadBundle(NULL,&f,&bundle,&pages) &&
             !ParseKernel(bundle->data,bundle->kernel_bytes,&kernel) && !validateTree(bundle);
    free((void *)bundle);
    if (fclose(f.stream)) ok = 0;
    return ok ? "valid" : "invalid";
}

static unsigned char slots[2][BOOT_GUARD_RECORD_BYTES];
static int readGuard(void *p, unsigned i, UINT8 *b) {
    (void)p;
    memcpy(b,slots[i],sizeof(slots[i]));
    return 0;
}
static int writeGuard(void *p, unsigned i, const UINT8 *b) {
    (void)p;
    memcpy(slots[i],b,sizeof(slots[i]));
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3 || strlen(argv[2]) != 1 || argv[2][0] < '0' || argv[2][0] > '4') {
        fprintf(stderr,"usage: firmware-replay PATH/EFI/DARWIN 0..4\n");
        return 2;
    }
    int folder = open(argv[1],O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
    if (folder < 0) { perror(argv[1]); return 2; }
    const char *main = inspect(folder,"BOOT.BIN");
    const char *prev = inspect(folder,"BOOT.PREV.BIN");
    close(folder);
    const unsigned attempts = argv[2][0]-'0';
    const struct boot_guard_io io = {readGuard,writeGuard,NULL};
    struct boot_guard g = {0};
    for (unsigned i = 0; i < attempts; ++i) {
        boot_guard_note_launcher(&io);
        boot_darwin_record_attempt(&io, boot_darwin_select_bundle(g.boot_bin) == BOOT_DARWIN_USE_PREV);
        boot_guard_read(&io,&g);
    }
    struct boot_os_probe probe = {0};
    probe.has_macos_bin = strcmp(main,"missing") != 0;
    probe.has_macos_prev = strcmp(prev,"missing") != 0;
    const char *selected;
    if (!(boot_compute_installed_os(&probe) & STAGE0_OS_MACOS)) selected = "unavailable";
    else if (boot_entry_should_pause("macos",&g,probe.has_macos_prev)) selected = "paused";
    else {
        boot_guard_note_launcher(&io);
        // DarwinLoaderBoot's FailBeforeExit retries PREV exactly once.
        int fallback = boot_darwin_select_bundle(g.boot_bin) == BOOT_DARWIN_USE_PREV || strcmp(main,"valid");
        if (fallback && strcmp(prev,"valid")) {
            selected = "failed";
            boot_record_entry_failure(&io,"macos",0);
        } else {
            selected = fallback ? "BOOT.PREV.BIN" : "BOOT.BIN";
            boot_darwin_record_attempt(&io,fallback);
        }
        boot_guard_read(&io,&g);
    }
    printf("{\"attempts\":%u,\"primary\":\"%s\",\"previous\":\"%s\",\"selected\":\"%s\",\"boot_bin\":%u,\"macos\":%u}\n",
           attempts,main,prev,selected,(unsigned)g.boot_bin,(unsigned)g.macos);
    return 0;
}
