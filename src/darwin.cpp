#include "darwin.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cctype>
#include <istream>
#include <cpuid.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fcntl.h>
#include <malloc.h>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <unistd.h>
#include <openssl/sha.h>
#ifdef DBA_VOICE
#include "voice-layout.inc"
constexpr size_t expectedSize=27744800, textSize=0x188d000, imageSize=0x1a18000,
    fileSize=0x19bf000, constSize=0x84000, baseVm=1ULL<<32, initStart=0x18906b0;
#else
#include "layout.inc"
constexpr size_t expectedSize=10697760, textSize=0x866000, imageSize=0x8c5000,
    fileSize=0x899000, constSize=0x1a000, baseVm=0, initStart=0x867120;
#endif

static unsigned char *image;
static bool trace;
static uintptr_t guard;
static FILE *darwinErr=stderr, *darwinOut=stdout;
static void barrier(){__atomic_thread_fence(__ATOMIC_SEQ_CST);}
template<class T> static bool swapIf(T oldValue, T newValue,volatile T *slot) {
    return __atomic_compare_exchange_n(slot,&oldValue,newValue,false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);
}
static int statusOk(...) { return 0; }
static void *nil(...) { return nullptr; }
template<typename T> struct SinCosPair { T sine; T cosine; };
static SinCosPair<float> pairF(float angle) {return {sinf(angle),cosf(angle)};}
static SinCosPair<double> pairD(double angle) {return {sin(angle),cos(angle)};}
static uint64_t nowNs() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}
static double caTime(){return nowNs()*1e-9;}
static void *darwinMap(void *a, size_t n, int prot, int flags,int fd,off_t off) {
    if(trace)fprintf(stderr,"map %zu p=%x f=%x fd=%d off=%ld\n",n,prot,flags,fd,off);
    int out=flags & (MAP_PRIVATE | MAP_SHARED | MAP_FIXED);
    if (flags&0x1000) out |= MAP_ANON;
    if (prot&PROT_EXEC) { errno=EACCES; return MAP_FAILED; }
    return mmap(a,n,prot,out,fd,off);
}
static int linuxFlags(int flags) {
    int out=flags&3;
    if (flags&8) out|=O_APPEND;
    if (flags&0x200) out|=O_CREAT;
    if (flags&0x400) out|=O_TRUNC;
    if (flags&0x800) out|=O_EXCL;
    if (flags&0x1000000) out|=O_CLOEXEC;
    return out;
}
static int darwinOpen(const char *path,int flags,mode_t mode) {
    int fd=open(path,linuxFlags(flags),mode);
    if (trace) fprintf(stderr,"open %s (%x) = %d\n",path,flags,fd);
    return fd;
}
static FILE *darwinFopen(const char *path,const char *mode) {
    auto *out=fopen(path,mode);
    if (trace) fprintf(stderr,"fopen %s (%s) = %s\n",path,mode,out?"ok":"failed");
    return out;
}
struct MacStat {
    int32_t dev; uint16_t mode,nlink; uint64_t ino;
    uint32_t uid,gid; int32_t rdev,pad;
    timespec atime,mtime,ctime,birth;
    int64_t size,blocks;
    int32_t blksize; uint32_t flags,gen; int32_t spare; int64_t unused[2];
};
static_assert(sizeof(MacStat)==144 && offsetof(MacStat,size)==96);
static void transfer(MacStat *d,const struct stat &s) {
    *d={}; d->dev=s.st_dev; d->mode=s.st_mode; d->nlink=s.st_nlink;
    d->ino=s.st_ino; d->uid=s.st_uid; d->gid=s.st_gid; d->rdev=s.st_rdev;
    d->atime=s.st_atim; d->mtime=s.st_mtim; d->ctime=s.st_ctim; d->birth=s.st_ctim;
    d->size=s.st_size; d->blocks=s.st_blocks; d->blksize=s.st_blksize;
}
static int macStat(const char *p,MacStat *out) {
    struct stat st; int r=stat(p,&st); if (!r) transfer(out,st); return r;
}
static int macFstat(int fd,MacStat *out) {
    struct stat st; int r=fstat(fd,&st); if (!r) transfer(out,st); return r;
}
static int macFcntl(int fd,int op,uintptr_t arg) {
    // Darwin F_PREALLOCATE allocates blocks without extending the logical EOF.
    if(op==42) {
        struct Reservation { uint32_t flags; int mode; int64_t offset, length,allocated; };
        auto *r=reinterpret_cast<Reservation *>(arg);
        struct stat st;
        if(!r||fstat(fd,&st))return -1;
        const off_t off=(r->mode==3?st.st_size:0)+r->offset;
        if (r->length<1||off<0) { errno=EINVAL;return -1; }
        int status=fallocate(fd,FALLOC_FL_KEEP_SIZE,off,r->length);
        if(status==0) r->allocated=r->length;
        return status;
    }
    if (op>=0 && op<=4)return fcntl(fd,op,arg);
    errno=EINVAL;return -1;
}
// macOS uses a nonzero signature in its static condition variable.
// A glibc condition starts with a zero waiter sequence.
static pthread_cond_t *nativeCond(void *slot) {
    auto p=static_cast<uint64_t *>(slot);
    uint64_t marker=0x3cb0b1bbU;
    __atomic_compare_exchange_n(p,&marker,0,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    return reinterpret_cast<pthread_cond_t *>(slot);
}
static void waitCond(void *c, pthread_mutex_t **m) { pthread_cond_wait(nativeCond(c),*m); }
static void scheduleCond(void *c,pthread_mutex_t **m,int64_t ns) {
    timespec deadline={ns/1000000000LL,ns%1000000000LL};
    pthread_cond_timedwait(nativeCond(c),*m,&deadline);
}
static void wakeCond(void *c){pthread_cond_signal(nativeCond(c));}
static void wakeAll(void *c){pthread_cond_broadcast(nativeCond(c));}
static void destroyCond(void *c){pthread_cond_destroy(nativeCond(c));}
static unsigned concurrency(){return 4;}
static int macLock(pthread_mutex_t *m) {
    // Darwin's static mutex marker is distinct from Linux's initial zero word.
    auto p=reinterpret_cast<uint32_t *>(m);
    uint32_t sig=0x32aaaba7U;
    __atomic_compare_exchange_n(p,&sig,0,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    return pthread_mutex_lock(m);
}
static int macSetName(const char *s) {return pthread_setname_np(pthread_self(),s);}
static void pattern16(void *p,const void *value,size_t n) {
    for(size_t i=0;i<n;i+=16) memcpy((char*)p+i,value,std::min(n-i,size_t(16)));
}
static int macSysctl(const char *s,void *out,size_t *n,const void *,size_t) {
    if(!n) { errno=EINVAL; return -1; }
    auto set=[&](const void *p,size_t len) {
        size_t cap=out?*n:0; *n=len;
        if(!out) return 0;
        if(cap<len) {errno=ENOMEM;return -1;}
        memcpy(out,p,len);return 0;
    };
    if(!strcmp(s,"hw.machine"))return set("x86_64",7);
    if(!strcmp(s,"machdep.cpu.brand_string")) {
        uint32_t brand[13]={};
        for(unsigned k=0;k<3;++k) {
            uint32_t *b=brand+4*k;
            __get_cpuid(0x80000002u+k,b,b+1,b+2,b+3);
        }
        return set(brand,strlen((char*)brand)+1);
    }
    int cpus=sysconf(_SC_NPROCESSORS_ONLN);
    if (!strcmp(s,"hw.ncpu")||!strcmp(s,"hw.physicalcpu")||!strcmp(s,"hw.logicalcpu")) return set(&cpus,sizeof(cpus));
    int64_t cache=0;
    if (!strcmp(s,"hw.l1dcachesize")) cache=sysconf(_SC_LEVEL1_DCACHE_SIZE);
    else if (!strcmp(s,"hw.l2cachesize")) cache=sysconf(_SC_LEVEL2_CACHE_SIZE);
    else if (!strcmp(s,"hw.l3cachesize")) cache=sysconf(_SC_LEVEL3_CACHE_SIZE);
    if(cache>0)return set(&cache,sizeof(cache));
    if(trace)fprintf(stderr,"sysctl %s unavailable\n",s);
    *n=0;errno=ENOENT;return -1;
}
extern "C" {
#ifdef DBA_VOICE
alignas(16) thread_local uint64_t macTls[352]={UINT64_MAX,0};
#else
alignas(16) thread_local uint64_t macTls[52]={0,UINT64_MAX};
#endif
void tlsAddress();
void stackProbe();
}
asm(".text\n"
    "tlsAddress:\n"
    "movq %fs:0,%rax\n"
    "leaq macTls@tpoff(%rax),%rax\n"
    "addq 16(%rdi),%rax\n"
    "ret\n"
    "stackProbe:\n"
    "pushq %r10\n"
    "pushq %r11\n"
    "leaq 24(%rsp),%r11\n"
    "movq %rax,%r10\n"
    "1: cmpq $4096,%r10\n"
    "jb 2f\n"
    "subq $4096,%r11\n"
    "testb $0,(%r11)\n"
    "subq $4096,%r10\n"
    "jmp 1b\n"
    "2: popq %r11\n"
    "popq %r10\n"
    "ret\n");
static void fault(int sig,siginfo_t *info,void *arg) {
    auto &g=static_cast<ucontext_t *>(arg)->uc_mcontext.gregs;
    uintptr_t ip=g[REG_RIP], imageStart=reinterpret_cast<uintptr_t>(image);
    dprintf(2,"engine fault %d address=%p pc=%p offset=0x%lx\n",sig,info->si_addr,(void*)ip,ip-imageStart);
    auto *fp=(uintptr_t*)g[REG_RBP];
    for (int i=0; i<20&&uintptr_t(fp)>=uintptr_t(g[REG_RSP])&&uintptr_t(fp)<uintptr_t(g[REG_RSP])+0x20000; ++i) {
        uintptr_t pc=fp[1]; dprintf(2," frame %d: %p offset=0x%lx\n",i,(void*)pc,pc-imageStart);
        if(fp[0]<=uintptr_t(fp))break;
        fp=(uintptr_t*)fp[0];
    }
    _Exit(128+sig);
}
[[noreturn]] static void unimplemented() {
    auto pc=(unsigned char*)__builtin_return_address(0);
    fprintf(stderr,"unsupported platform call at %tx",pc-image);
    if (pc>=image+5 && pc<image+textSize && pc[-5]==0xe8) {
        int32_t d; memcpy(&d,pc-4,4); auto *stub=pc+d;
        if(stub>=image && stub+6<=image+textSize && stub[0]==0xff&&stub[1]==0x25) {
            memcpy(&d,stub+2,4);
            for(auto &i:imports) if (i.slot==stub+6+d-image) fprintf(stderr," %s",i.name);
        }
    }
    fprintf(stderr,"\n"); _Exit(71);
}
// Darwin's inlined ASCII classification reads runetype[byte] at +0x3c.
// Provide the C locale used by the tokenizer, including its whitespace bit,
// rather than reading a system-specific table with Linux's different layout.
struct DarwinRunes {
    std::array<unsigned char,60> header{};
    uint32_t type[256]{};
    int32_t lower[256]{},upper[256]{};
    DarwinRunes() {
        for(int i=0;i<256;i++) {
            lower[i]=i;upper[i]=i;
            if(i>127)continue;
            lower[i]=std::tolower(i); upper[i]=std::toupper(i);
            type[i]=(std::isalpha(i)?0x100:0)|(std::iscntrl(i)?0x200:0)|
                (std::isdigit(i)?0x400:0)|(std::isgraph(i)?0x800:0)|
                (std::islower(i)?0x1000:0)|(std::ispunct(i)?0x2000:0)|
                (std::isspace(i)?0x4000:0)|(std::isupper(i)?0x8000:0)|
                (std::isxdigit(i)?0x10000:0)|(std::isblank(i)?0x20000:0)|
                (std::isprint(i)?0x40000:0);
            if(std::isdigit(i))type[i]|=i-'0';
            else if(std::isxdigit(i))type[i]|=std::tolower(i)-'a'+10;
        }
    }
};
static DarwinRunes runeLocale;
static int maskRune(int code,unsigned mask) {
    return code>=0&&code<256 ? int(runeLocale.type[code]&mask) : 0;
}
// Darwin's mbstate_t occupies 128 bytes. Its fpos is therefore returned
// indirectly, while the same C++ operation on Linux uses two registers.
struct MacPosition { char state[128]; int64_t offset; };
static MacPosition macTell(std::istream *stream) {
    auto *buf=stream->rdbuf();
    using Tell=MacPosition(*)(void*,int64_t,unsigned,unsigned);
    auto *v=*reinterpret_cast<void***>(buf);
    auto address=reinterpret_cast<unsigned char *>(v[4]);
    if(address>=image&&address<image+textSize)
        return reinterpret_cast<Tell>(address)(buf,0,unsigned(std::ios::cur),unsigned(std::ios::in));
    MacPosition pos{};pos.offset=static_cast<std::streamoff>(stream->tellg());return pos;
}
static std::istream &macSeek(std::istream *stream,MacPosition position) {
    auto *buf=stream->rdbuf();
    auto *v=*reinterpret_cast<void***>(buf);
    auto address=reinterpret_cast<unsigned char *>(v[5]);
    if(address>=image&&address<image+textSize){
        using Seek=MacPosition(*)(void*,MacPosition,unsigned);
        auto res=reinterpret_cast<Seek>(address)(buf,position,unsigned(std::ios::in));
        if(res.offset<0)stream->setstate(std::ios::failbit);
        return *stream;
    }
    return stream->seekg(std::streampos(position.offset));
}
static std::istream &macSeekOffset(std::istream *stream,int64_t offset,unsigned dir){
    auto *buf=stream->rdbuf();
    auto *v=*reinterpret_cast<void***>(buf);
    auto address=reinterpret_cast<unsigned char *>(v[4]);
    if(address>=image&&address<image+textSize){
        using Seek=MacPosition(*)(void*,int64_t,unsigned,unsigned);
        auto res=reinterpret_cast<Seek>(address)(buf,offset,dir,unsigned(std::ios::in));
        if(res.offset<0)stream->setstate(std::ios::failbit);
        return *stream;
    }
    return stream->seekg(offset,static_cast<std::ios::seekdir>(dir));
}
static void *resolve(const Import &imp) {
    const char *n=imp.name;
#define HOOK(name,fn) if(!strcmp(n,name)) return reinterpret_cast<void*>(fn)
    HOOK("__ZNSt3__118condition_variable10notify_allEv",&wakeAll);
    HOOK("__ZNSt3__118condition_variable10notify_oneEv",&wakeCond);
    HOOK("__ZNSt3__118condition_variable4waitERNS_11unique_lockINS_5mutexEEE",&waitCond);
    HOOK("__ZNSt3__118condition_variable15__do_timed_waitERNS_11unique_lockINS_5mutexEEENS_6chrono10time_pointINS5_12system_clockENS5_8durationIxNS_5ratioILl1ELl1000000000EEEEEEE",&scheduleCond);
    HOOK("__ZNSt3__118condition_variableD1Ev",&destroyCond);
    HOOK("__ZNSt3__16thread20hardware_concurrencyEv",&concurrency);
    HOOK("_OSMemoryBarrier",&barrier);
    HOOK("_OSAtomicCompareAndSwap32",&swapIf<int32_t>);
    HOOK("_OSAtomicCompareAndSwap64Barrier",&swapIf<int64_t>);
    HOOK("_OSAtomicCompareAndSwapLongBarrier",&swapIf<long>);
    HOOK("___stdoutp",&darwinOut); HOOK("___stack_chk_guard",&guard); HOOK("___stderrp",&darwinErr);
    HOOK("____chkstk_darwin",&stackProbe); HOOK("__tlv_bootstrap",&tlsAddress);
    HOOK("__tlv_atexit",&statusOk); HOOK("___cxa_atexit",&statusOk);
    HOOK("___sincosf_stret",&pairF); HOOK("___sincos_stret",&pairD);
    HOOK("___error",&__errno_location); HOOK("___bzero",&bzero);
    HOOK("__ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5tellgEv",&macTell);
    HOOK("__ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgENS_4fposI11__mbstate_tEE",&macSeek);
    HOOK("__ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgExNS_8ios_base7seekdirE",&macSeekOffset);
    HOOK("__DefaultRuneLocale",&runeLocale); HOOK("___maskrune",&maskRune);
    HOOK("___tolower",&tolower); HOOK("___toupper",&toupper);
    HOOK("_malloc_size",&malloc_usable_size);
    HOOK("_fcntl",&macFcntl);
    HOOK("_mmap",&darwinMap); HOOK("_open",&darwinOpen);
    HOOK("_fopen",&darwinFopen);
    HOOK("_stat$INODE64",&macStat); HOOK("_fstat$INODE64",&macFstat);
    HOOK("_realpath$DARWIN_EXTSN",&realpath); HOOK("_memset_pattern16",&pattern16);
    HOOK("_pthread_mutex_lock",&macLock); HOOK("__ZNSt3__15mutex4lockEv",&macLock);
    HOOK("_pthread_setname_np",&macSetName); HOOK("_sysctlbyname",&macSysctl);
    HOOK("_mach_absolute_time",&nowNs); HOOK("_CACurrentMediaTime",&caTime);
    HOOK("_objc_autoreleasePoolPush",&nil); HOOK("_objc_autoreleasePoolPop",&statusOk);
    HOOK("_MTLCreateSystemDefaultDevice",&nil);
    HOOK("_objc_msgSend",&nil); HOOK("_objc_retain",&nil); HOOK("_objc_release",&statusOk);
    HOOK("_objc_retainAutoreleasedReturnValue",&nil);
#undef HOOK
    // No Swift app, Objective-C UI, or network SDK is loaded.
    if (!strcmp(imp.library,"libc++")||!strcmp(imp.library,"libSystem")) {
        if (n[0]=='_') if(auto p=dlsym(RTLD_DEFAULT,n+1))return p;
        if(trace) fprintf(stderr,"unbound %s\n",n);
    }
    return (void*)&unimplemented;
}
Image::Image(const char *path) {
    trace=getenv("DBA_TRACE");
#ifdef DBA_VOICE
    // The CPU dispatcher checks Darwin's optional commpage AVX-512 flag
    // when XCR0 does not advertise it. A zeroed, read-only page advertises
    // no extra capabilities beyond the actual CPUID/XCR0 results.
    void *wanted=reinterpret_cast<void *>(0x7fffffe00000ULL);
    auto *page=mmap(wanted,4096,PROT_READ,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(page!=wanted) { perror("CPU compatibility page"); _Exit(70); }
#endif
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat st;
    if(fd<0||fstat(fd,&st)||st.st_size!=expectedSize) { perror("image"); _Exit(66); }

    auto raw=static_cast<unsigned char *>(mmap(nullptr,st.st_size,PROT_READ,MAP_PRIVATE,fd,0));
    close(fd);
    if(raw==MAP_FAILED) _Exit(70);
    unsigned char sha[SHA256_DIGEST_LENGTH]; char hex[65];
    SHA256(raw,st.st_size,sha);
    for(int i=0;i<32;++i) snprintf(hex+2*i,3,"%02x",sha[i]);
    if(strcmp(hex,imageSha)) { fputs("unsupported engine hash\n",stderr); _Exit(65); }
    image=base=static_cast<unsigned char *>(mmap(nullptr,imageSize,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    if(base==MAP_FAILED) _Exit(70);
    memcpy(base,raw,fileSize);
    munmap(raw,st.st_size);
    if(getrandom(&guard,sizeof(guard),0)!=sizeof(guard)) _Exit(70);
    for(auto pos:relocs) {
        uintptr_t val; memcpy(&val,base+pos,8); val+=uintptr_t(base)-baseVm; memcpy(base+pos,&val,8);
    }
    for(const auto &imp:imports) {
        uintptr_t val=uintptr_t(resolve(imp))+imp.addend; memcpy(base+imp.slot,&val,8);
    }
    if(mprotect(base,textSize,PROT_READ|PROT_EXEC)||mprotect(base+textSize,constSize,PROT_READ)) _Exit(70);
    if(trace) {
        fprintf(stderr,"image %p\n",base);
        struct sigaction sa{};sa.sa_flags=SA_SIGINFO|SA_RESETHAND; sa.sa_sigaction=fault;
        for(int sig:{SIGSEGV,SIGILL,SIGBUS,SIGFPE,SIGABRT}) sigaction(sig,&sa,nullptr);
    }
}
void Image::initialize() {
    // Initializers preceding the C++ core belong to the Swift/ObjC wrapper.
#ifdef DBA_VOICE
    for(int i=12;i<=33;++i) {
#else
    for(int i=10;i<162;++i) {
#endif
        const auto init=at<void(*)()>(initStart)[i];
        if(trace) fprintf(stderr,"init %d %tx\n",i,(unsigned char*)init-base);
        init();
    }
}
