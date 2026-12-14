/*
 * ls_interpose.c — Launch Services interposer for Classic apps.
 *
 * When Finder tries to open a Classic (68K/PPC) app and Launch Services
 * returns -10828 (kLSNoClassicEnvironmentErr), this interposer catches it,
 * launches the app via classic_launcher, and returns noErr to Finder so
 * the (/) prohibition overlay is suppressed.
 *
 * Build:
 *   gcc -dynamiclib -o ls_interpose.dylib ls_interpose.c
 *   -framework CoreFoundation -framework CoreServices
 *
 * Usage:
 *   DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES=ls_interpose.dylib
 *   /System/Library/CoreServices/Finder.app/Contents/MacOS/Finder
 *
 * Only works on Leopard PPC (10.5.x) where DYLD_INSERT_LIBRARIES is not
 * blocked by SIP on system binaries.
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <spawn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <dlfcn.h>

static OSStatus (*real_LSOpenURLsWithRole)(CFArrayRef, LSRolesMask, const AEKeyDesc *,
                                           const LSApplicationParameters *,
                                           ProcessSerialNumber *, CFIndex) = NULL;

static void log_line(const char *fmt, ...) {
    FILE *f = fopen("/tmp/classic_launch.log", "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    fprintf(f, "\n");
    fclose(f);
}

OSStatus LSOpenURLsWithRole(CFArrayRef inURLs, LSRolesMask inRole,
                            const AEKeyDesc *inAEParam,
                            const LSApplicationParameters *inAppParams,
                            ProcessSerialNumber *outPSNs, CFIndex inMaxPSNCount) {
    if (!real_LSOpenURLsWithRole)
        real_LSOpenURLsWithRole = dlsym(RTLD_NEXT, "LSOpenURLsWithRole");

    OSStatus r = real_LSOpenURLsWithRole(inURLs, inRole, inAEParam,
                                         inAppParams, outPSNs, inMaxPSNCount);

    if (r == kLSNoClassicEnvironmentErr) {
        /* OS blocked a Classic app - route to emulator backend */
        for (CFIndex i = 0; i < CFArrayGetCount(inURLs); i++) {
            CFURLRef url = (CFURLRef)CFArrayGetValueAtIndex(inURLs, i);
            char path[1024] = {0};
            CFURLGetFileSystemRepresentation(url, true, (UInt8 *)path, sizeof(path));
            log_line("CLASSIC_LAUNCH_REQUEST: %s", path);

            /* Fork so we don't block Finder while the emulator runs */
            pid_t pid = fork();
            if (pid == 0) {
                /* Child: launch the emulator with the app path */
                extern char **environ;
                const char *argv[] = {
                    "/Users/ludgates/bin/classic_launcher",
                    path,
                    NULL
                };
                posix_spawn(NULL, "/Users/ludgates/bin/classic_launcher",
                            NULL, NULL, (char * const *)argv, environ);
                _exit(0);
            } else if (pid > 0) {
                /* Parent: don't wait, return immediately to Finder */
                log_line("CLASSIC_LAUNCH_SPAWNED: pid=%d path=%s", (int)pid, path);
            } else {
                log_line("CLASSIC_LAUNCH_FORK_FAILED: path=%s", path);
            }
        }
        /* Report success to the caller (Finder) - app is routed to emulator */
        return noErr;
    }
    return r;
}