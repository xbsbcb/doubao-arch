#include "darwin.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <string>
#include <cstdlib>
#include <unistd.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <linux/landlock.h>
#include <seccomp.h>

void restrictEngine(const char *dict) {
    umask(0077);
    rlimit noCore{0,0}; setrlimit(RLIMIT_CORE, &noCore);
    if (prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)) _Exit(71);
    const int abi=syscall(SYS_landlock_create_ruleset,nullptr,0,LANDLOCK_CREATE_RULESET_VERSION);
    if (abi<1) { perror("landlock"); _Exit(71); }
    landlock_ruleset_attr rules{};
    rules.handled_access_fs=(1ULL<<(abi>=3?15:abi>=2?14:13))-1;
    const int rfd=syscall(SYS_landlock_create_ruleset,&rules,sizeof(rules),0);
    landlock_path_beneath_attr item{};
    item.allowed_access=LANDLOCK_ACCESS_FS_READ_FILE;
    struct stat target;
    if(stat(dict,&target))_Exit(71);
    const bool directory=S_ISDIR(target.st_mode);
    if(!directory) {
        const std::string path=dict;
        const std::string dir=path.substr(0,path.rfind('/'));
        struct stat lnk;
        if(lstat(dict,&lnk)|| !S_ISLNK(lnk.st_mode) || !dir.ends_with("/asr-cache")) _Exit(71);
        landlock_path_beneath_attr cache{};
        cache.parent_fd=open(dir.c_str(),O_PATH|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        cache.allowed_access=LANDLOCK_ACCESS_FS_READ_FILE|LANDLOCK_ACCESS_FS_READ_DIR|
            LANDLOCK_ACCESS_FS_MAKE_REG|LANDLOCK_ACCESS_FS_MAKE_DIR|
            LANDLOCK_ACCESS_FS_WRITE_FILE|LANDLOCK_ACCESS_FS_REMOVE_FILE|
            LANDLOCK_ACCESS_FS_REMOVE_DIR;
        if(abi>=3)cache.allowed_access|=LANDLOCK_ACCESS_FS_TRUNCATE;
        if(cache.parent_fd<0 || syscall(SYS_landlock_add_rule,rfd,LANDLOCK_RULE_PATH_BENEATH,&cache,0))_Exit(71);
        close(cache.parent_fd);
    }
    if(directory) item.allowed_access|=LANDLOCK_ACCESS_FS_READ_DIR;
    item.parent_fd=open(dict,O_PATH|O_CLOEXEC);
    if(rfd<0||item.parent_fd<0||syscall(SYS_landlock_add_rule,rfd,LANDLOCK_RULE_PATH_BENEATH,&item,0)||
       syscall(SYS_landlock_restrict_self,rfd,0)) { perror("landlock rules"); _Exit(71); }
    close(item.parent_fd);close(rfd);
    auto ctx=seccomp_init(SCMP_ACT_ALLOW);
    for (int s : {SCMP_SYS(socket),SCMP_SYS(socketpair),SCMP_SYS(connect),SCMP_SYS(execve),
         SCMP_SYS(execveat),SCMP_SYS(ptrace),SCMP_SYS(process_vm_writev),SCMP_SYS(process_vm_readv),
         SCMP_SYS(io_uring_setup),SCMP_SYS(pidfd_getfd),SCMP_SYS(mount),SCMP_SYS(kill)}) {
        if(seccomp_rule_add(ctx,SCMP_ACT_ERRNO(EPERM),s,0)) _Exit(71);
    }
    if(seccomp_load(ctx)) { perror("seccomp");_Exit(71); }
    seccomp_release(ctx);
}
