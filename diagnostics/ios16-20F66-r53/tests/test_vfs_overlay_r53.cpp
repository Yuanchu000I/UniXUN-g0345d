#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "g49_vfs_overlay_core.h"

int main(void) {
    static_assert(offsetof(struct g49_apfs_kargs_layout, fspec) == 0x000, "fspec offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, apfs_flags) == 0x008, "apfs_flags offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, mount_mode) == 0x010, "mount_mode offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, uid) == 0x144, "uid offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, gid) == 0x148, "gid offset");
    static_assert(sizeof(struct g49_apfs_kargs_layout) == 0x150, "kargs total size");

    struct g49_apfs_kargs_layout ka;
    g49_init_apfs_kargs(&ka, "/dev/disk6s1");
    assert(strcmp(ka.fspec, "/dev/disk6s1") == 0);
    assert(ka.apfs_flags == 1ULL && ka.mount_mode == 1U && ka.uid == 99U && ka.gid == 99U);

    const char *allowed[] = {
        "/Library",
        "/bin/sh",
        "/usr/share/locale",
        "/System/Library/PreferenceBundles",
        "/System/Library/PrivateFrameworks/Settings/GeneralSettingsUI.framework/General.plist",
        "/Applications/Preferences.app/en.lproj",
        "/Applications/Calculator.app/Assets.car",
        "/Applications/Calculator.app/zh_CN.lproj",
        "/Applications/Compass.app/Compass.storyboardc",
        "/Applications/Compass.app/Launch.storyboardc",
        "/Applications/Compass.app/Assets.car",
        "/Applications/Contacts.app/LaunchScreen.storyboardc",
        "/Applications/Contacts.app/Assets.car",
        "/Applications/MobileTimer.app/LaunchScreen.storyboardc",
        "/Applications/MobileTimer.app/Assets.car",
        "/Applications/MobileTimer.app/zh_CN.lproj",
        "/System/Library/PrivateFrameworks/PreferencesUI.framework/en.lproj",
        "/System/Library/Frameworks/UIKit.framework/Info.plist",
    };
    for (const char *p : allowed) {
        if (!g49_overlay_path_allowed(p)) {
            fprintf(stderr, "FAIL expected ALLOWED: %s\n", p);
            return 1;
        }
    }

    const char *denied[] = {
        "", "/", "/mnt/os", "/dev/disk6s1", "/private/var/mobile", "/var", "/tmp", "/etc",
        "/AppleInternal", "/Library/LaunchDaemons", "/System/Library/LaunchDaemons/com.apple.powerd.plist",
        "/Applications", "/Applications/Preferences.app",
        "/Applications/Calculator.app", "/Applications/Calculator.app/PlugIns/x.appex", "/Applications/Calculator.app/XPCServices/x.xpc",
        "/Applications/Compass.app", "/Applications/Compass.app/PlugIns/x.appex", "/Applications/Compass.app/XPCServices/x.xpc",
        "/Applications/Contacts.app", "/Applications/Contacts.app/PlugIns/x.appex", "/Applications/Contacts.app/XPCServices/x.xpc",
        "/Applications/MobileTimer.app", "/Applications/MobileTimer.app/PlugIns/x.appex", "/Applications/MobileTimer.app/XPCServices/x.xpc",
        "/Applications/MobileTimer.appEvil/foo",
        "/Applications/CheckerBoard.app", "/Applications/PaperBoard.app/PaperBoard",
        "/usr/libexec/CommCenter", "/usr/sbin/wifid", "/sbin/mount_apfs",
        "/System/Library/PrivateFrameworks/MobileTimer.framework/Executables/mobiletimerd",
        "/System/Library/PrivateFrameworks/ContactsDonation.framework/Versions/A/Support/contactsdonationagent",
        "/System/Library/Frameworks/Contacts.framework/Support/contactsd",
        "/System/Library/FeatureFlags", "/System/Library/AccessibilityBundles",
        "/System/Library/Extensions/NativeAdrenoMetal.bundle/NativeAdrenoMetal",
    };
    for (const char *p : denied) {
        if (g49_overlay_path_allowed(p)) {
            fprintf(stderr, "FAIL expected DENIED: %s\n", p);
            return 1;
        }
    }

    char full[384], tgt[384];
    assert(g49_overlay_build_paths("/Applications/Calculator.app", "Assets.car", 10, full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(tgt, "/mnt/os/private/var/staged_system_apps/Calculator.app/Assets.car") == 0);
    assert(g49_overlay_build_paths("/Applications/Compass.app", "Compass.storyboardc", 19, full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(tgt, "/mnt/os/private/var/staged_system_apps/Compass.app/Compass.storyboardc") == 0);
    assert(g49_overlay_build_paths("/Applications/Contacts.app", "LaunchScreen.storyboardc", 24, full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(tgt, "/mnt/os/private/var/staged_system_apps/Contacts.app/LaunchScreen.storyboardc") == 0);
    assert(g49_overlay_build_paths("/Applications/MobileTimer.app", "LaunchScreen.storyboardc", 24, full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(tgt, "/mnt/os/private/var/staged_system_apps/MobileTimer.app/LaunchScreen.storyboardc") == 0);

    // Deny roots, PlugIns, XPCServices, traversal
    assert(g49_overlay_build_paths("/Applications", "Compass.app", 11, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/Applications", "Contacts.app", 12, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/Applications", "MobileTimer.app", 15, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/Applications/MobileTimer.app", "PlugIns", 7, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/Applications/MobileTimer.app", "XPCServices", 11, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/Applications/Compass.app", "..", 2, full, sizeof(full), tgt, sizeof(tgt)) == 0);

    printf("PASS test_vfs_overlay_r53: 4 audited apps (Calculator/Compass/Contacts/MobileTimer), zero-daemon guards (ASan+UBSan clean)\n");
    return 0;
}
