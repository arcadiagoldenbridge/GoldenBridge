/*
 * golden_gate_launcher.m
 *
 * Installer entry point injected into the Golden Gate hybrid BaseSystem.
 * Replaces InstallAssistant inside BaseSystem (the original is kept as
 * InstallAssistant.apple). At USB boot, the macOS installer environment starts
 * this executable through Recovery Springboard's IsInstallAssistant button.
 *
 * It immediately offers the GoldenBridge hybrid deployment script
 * (deploy-goldengate-hybrid.sh) with a target volume picker, instead of letting
 * Apple OSInstaller reject the modified SharedSupport.dmg.
 *
 * Build:
 *   clang -fobjc-arc -arch x86_64 -mmacosx-version-min=10.15 \
 *         -framework Cocoa -framework Foundation -o golden_gate_launcher golden_gate_launcher.m
 */

#import <Cocoa/Cocoa.h>
#import <Foundation/Foundation.h>

static NSString *const kHybridFolder = @"GoldenGate_Hybrid";
static NSString *const kDeployScript = @"deploy-goldengate-hybrid.sh";
static NSString *const kEmbeddedDeployScript = @"/usr/local/libexec/golden-gate-hybrid/deploy-goldengate-hybrid.sh";

static void GGLog(NSString *message) {
    NSString *line = [NSString stringWithFormat:@"%@\n", message];
    FILE *file = fopen("/var/log/golden-gate-hybrid-launcher.log", "a");
    if (file != NULL) {
        fputs(line.UTF8String, file);
        fclose(file);
    }
}

static NSArray<NSString *> *VolumeNames(void) {
    NSArray<NSString *> *names = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:@"/Volumes" error:nil];
    return names ?: @[];
}

static NSString *FindHybridPayloadDir(void) {
    NSFileManager *fm = [NSFileManager defaultManager];
    for (NSString *volume in VolumeNames()) {
        NSString *dir = [@"/Volumes" stringByAppendingPathComponent:volume];
        NSString *hybrid = [dir stringByAppendingPathComponent:kHybridFolder];
        NSString *script = [hybrid stringByAppendingPathComponent:kDeployScript];
        if ([fm fileExistsAtPath:script]) {
            return hybrid;
        }
    }
    return nil;
}

static NSString *InstallerVolumePath(void) {
    NSFileManager *fm = [NSFileManager defaultManager];
    for (NSString *volume in VolumeNames()) {
        NSString *dir = [@"/Volumes" stringByAppendingPathComponent:volume];
        NSString *app = [dir stringByAppendingPathComponent:@"Install macOS Golden Gate.app"];
        NSString *shared = [app stringByAppendingPathComponent:@"Contents/SharedSupport/SharedSupport.dmg"];
        if ([fm fileExistsAtPath:shared]) {
            return dir;
        }
    }
    return nil;
}

static NSDictionary *DiskUtilInfo(NSString *identifier) {
    NSTask *task = [[NSTask alloc] init];
    task.launchPath = @"/usr/sbin/diskutil";
    task.arguments = @[@"info", @"-plist", identifier];
    NSPipe *pipe = [NSPipe pipe];
    task.standardOutput = pipe;
    task.standardError = [NSFileHandle fileHandleWithNullDevice];
    @try {
        [task launch];
        [task waitUntilExit];
    } @catch (NSException *exception) {
        return @{};
    }
    NSData *data = [pipe.fileHandleForReading readDataToEndOfFile];
    if (data.length == 0) {
        return @{};
    }
    id plist = [NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:nil];
    return [plist isKindOfClass:NSDictionary.class] ? plist : @{};
}

static NSArray<NSDictionary *> *CandidateTargets(NSString *installerVolume) {
    NSMutableArray<NSDictionary *> *targets = [NSMutableArray array];
    NSMutableSet<NSString *> *seen = [NSMutableSet set];
    NSFileManager *fm = [NSFileManager defaultManager];

    void (^addTarget)(NSString *, NSString *, NSString *) = ^(NSString *label, NSString *target, NSString *key) {
        if (target.length == 0 || key.length == 0 || [seen containsObject:key]) {
            return;
        }
        [seen addObject:key];
        [targets addObject:@{@"label": label, @"target": target}];
    };

    // Mounted volumes under /Volumes first (practical target volumes).
    for (NSString *volume in VolumeNames()) {
        NSString *path = [@"/Volumes" stringByAppendingPathComponent:volume];
        BOOL isDir = NO;
        if (![fm fileExistsAtPath:path isDirectory:&isDir] || !isDir) {
            continue;
        }
        if ([path isEqualToString:@"/Volumes/Macintosh HD"] || [path hasPrefix:@"/Volumes/Shared Support"]) {
            continue;
        }
        if (installerVolume.length && [path isEqualToString:installerVolume]) {
            continue;
        }
        if ([fm fileExistsAtPath:[path stringByAppendingPathComponent:kHybridFolder]]) {
            continue;
        }
        if ([fm fileExistsAtPath:[path stringByAppendingPathComponent:@"Install macOS Golden Gate.app"]]) {
            continue;
        }
        addTarget([NSString stringWithFormat:@"%@ (mounted at %@)", volume, path], path, path);
    }

    // All physical disk partitions, including unmounted ones (deploy script mounts them).
    NSTask *task = [[NSTask alloc] init];
    task.launchPath = @"/usr/sbin/diskutil";
    task.arguments = @[@"list", @"-plist", @"physical"];
    NSPipe *pipe = [NSPipe pipe];
    task.standardOutput = pipe;
    task.standardError = [NSFileHandle fileHandleWithNullDevice];
    @try {
        [task launch];
        [task waitUntilExit];
    } @catch (NSException *exception) {
        task = nil;
    }
    if (task != nil) {
        NSData *data = [pipe.fileHandleForReading readDataToEndOfFile];
        id plist = [NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:nil];
        if ([plist isKindOfClass:NSDictionary.class]) {
            for (NSDictionary *disk in plist[@"AllDisksAndPartitions"]) {
                for (NSDictionary *partition in disk[@"Partitions"]) {
                    NSString *ident = partition[@"DeviceIdentifier"];
                    NSString *content = partition[@"Content"] ?: @"";
                    if (ident.length == 0) continue;
                    if ([content isEqualToString:@"EFI"] || [content isEqualToString:@"Apple_Boot"] ||
                        [content isEqualToString:@"Apple_KernelCoreDump"] || [content isEqualToString:@"Microsoft Reserved"]) {
                        continue;
                    }
                    if ([content isEqualToString:@"Apple_APFS"]) {
                        continue; // APFS container: its mounted volumes are listed above
                    }
                    NSDictionary *info = DiskUtilInfo(ident);
                    NSNumber *size = info[@"Size"] ?: partition[@"Size"] ?: @0;
                    if (size.longLongValue < 16000000000LL) {
                        continue;
                    }
                    NSString *mountPoint = info[@"MountPoint"] ?: @"";
                    if (mountPoint.length > 0 && ([mountPoint isEqualToString:@"/"] || [mountPoint hasPrefix:@"/System/Volumes/"])) {
                        continue;
                    }
                    if (mountPoint.length > 0 && installerVolume.length && [mountPoint isEqualToString:installerVolume]) {
                        continue;
                    }
                    if (mountPoint.length > 0 && [fm fileExistsAtPath:[mountPoint stringByAppendingPathComponent:kHybridFolder]]) {
                        continue;
                    }
                    NSString *name = info[@"VolumeName"] ?: partition[@"VolumeName"] ?: @"";
                    if (name.length == 0) name = ident;
                    NSString *label;
                    if (mountPoint.length > 0) {
                        label = [NSString stringWithFormat:@"%@ (%@, %@) - mounted at %@", name, ident, content, mountPoint];
                        addTarget(label, mountPoint, mountPoint);
                    } else {
                        label = [NSString stringWithFormat:@"%@ (%@, %@) - will be mounted", name, ident, content];
                        addTarget(label, ident, ident);
                    }
                }
            }
        }
    }
    return targets;
}

@interface GGDeployController : NSObject <NSApplicationDelegate>
@property (nonatomic, strong) NSString *deployScript;
@property (nonatomic, strong) NSString *installerVolume;
@property (nonatomic, strong) NSPopUpButton *popup;
@property (nonatomic, strong) NSTextField *customField;
@property (nonatomic, strong) NSWindow *progressWindow;
@property (nonatomic, strong) NSTextView *logView;
@property (nonatomic, strong) NSTask *task;
@end

@implementation GGDeployController

- (void)appendLog:(NSString *)text {
    if (text.length == 0) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (self.logView == nil) return;
        [self.logView.textStorage appendAttributedString:[[NSAttributedString alloc] initWithString:text attributes:@{NSFontAttributeName: [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular]}]];
        [self.logView scrollToEndOfDocument:nil];
    });
}

- (void)runAppleInstallerFallback {
    NSString *original = @"/Install macOS Tahoe.app/Contents/MacOS/InstallAssistant.apple";
    NSFileManager *fm = [NSFileManager defaultManager];
    if (![fm isExecutableFileAtPath:original]) {
        NSAlert *alert = [NSAlert new];
        alert.messageText = @"Golden Gate Hybrid payload not found";
        alert.informativeText = @"Copy the GoldenGate_Hybrid folder to the root of the installer USB, or flash the USB with GoldenBridge.";
        [alert addButtonWithTitle:@"Quit"];
        [alert runModal];
        [NSApp terminate:nil];
        return;
    }
    NSArray<NSString *> *args = [[NSProcessInfo processInfo] arguments];
    NSArray<NSString *> *forwarded = args.count > 1 ? [args subarrayWithRange:NSMakeRange(1, args.count - 1)] : @[];
    NSTask *task = [[NSTask alloc] init];
    task.launchPath = original;
    task.arguments = forwarded;
    @try {
        [task launch];
        [task waitUntilExit];
    } @catch (NSException *exception) {
        GGLog([NSString stringWithFormat:@"Fallback Apple installer failed: %@", exception]);
    }
    [NSApp terminate:nil];
}

- (void)startFlow {
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *payloadDir = FindHybridPayloadDir();
    NSString *installerVolume = InstallerVolumePath();
    self.installerVolume = installerVolume;

    if (payloadDir != nil) {
        self.deployScript = [payloadDir stringByAppendingPathComponent:kDeployScript];
    } else if ([fm isExecutableFileAtPath:kEmbeddedDeployScript] &&
               (installerVolume != nil || [fm fileExistsAtPath:@"/Volumes"])) {
        self.deployScript = kEmbeddedDeployScript;
    } else {
        GGLog(@"No GoldenGate_Hybrid payload or installer volume found");
        [self runAppleInstallerFallback];
        return;
    }

    NSArray<NSDictionary *> *targets = CandidateTargets(installerVolume);

    NSAlert *alert = [NSAlert new];
    alert.messageText = @"macOS 27 Golden Gate [Experimental Hybrid]";
    alert.informativeText = @"Apple OSInstaller rejects the modified SharedSupport.dmg.\n\nGoldenBridge will run deploy-goldengate-hybrid.sh to restore the Golden Gate 27.2.1 rootfs and install the Tahoe x86_64 kernel, BootKernelExtensions.kc, hao-runtime and Tahoe donors.\n\nWARNING: the selected target volume will be erased. This build has not been boot tested.";
    NSView *accessory = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 520, 78)];
    NSTextField *targetLabel = [NSTextField labelWithString:@"Target volume (erased):"];
    targetLabel.frame = NSMakeRect(0, 56, 520, 18);
    [accessory addSubview:targetLabel];

    NSPopUpButton *popup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 30, 520, 26) pullsDown:NO];
    if (targets.count == 0) {
        [popup addItemWithTitle:@"No target found - enter a path below"];
        popup.enabled = NO;
    } else {
        for (NSDictionary *entry in targets) {
            [popup addItemWithTitle:entry[@"label"]];
            popup.lastItem.representedObject = entry[@"target"];
        }
    }
    [accessory addSubview:popup];
    self.popup = popup;

    NSTextField *custom = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 2, 520, 22)];
    custom.placeholderString = @"Optional custom target path (e.g. /Volumes/MyDisk or disk2s1)";
    [accessory addSubview:custom];
    self.customField = custom;

    alert.accessoryView = accessory;
    [alert addButtonWithTitle:@"Deploy (Erase Target)"];
    [alert addButtonWithTitle:@"Quit"];
    NSModalResponse choice = [alert runModal];
    if (choice != NSAlertFirstButtonReturn) {
        [NSApp terminate:nil];
        return;
    }

    NSString *target = [self.customField.stringValue stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (target.length == 0) {
        target = [self.popup.selectedItem.representedObject copy] ?: @"";
    }
    if (target.length == 0) {
        NSAlert *error = [NSAlert new];
        error.messageText = @"No target volume selected";
        error.informativeText = @"Select a target volume or type a path (for example /Volumes/MyDisk or disk2s1).";
        [error addButtonWithTitle:@"Quit"];
        [error runModal];
        [NSApp terminate:nil];
        return;
    }
    if (self.installerVolume.length && [target isEqualToString:self.installerVolume]) {
        NSAlert *error = [NSAlert new];
        error.messageText = @"Refusing to erase the installer USB";
        error.informativeText = @"Select a different target volume.";
        [error addButtonWithTitle:@"Quit"];
        [error runModal];
        [NSApp terminate:nil];
        return;
    }

    NSAlert *confirm = [NSAlert new];
    confirm.messageText = [NSString stringWithFormat:@"Erase '%@' and deploy Golden Gate hybrid?", target];
    confirm.informativeText = @"All data on the target volume will be lost. This cannot be undone.";
    [confirm addButtonWithTitle:@"Deploy and Erase"];
    [confirm addButtonWithTitle:@"Cancel"];
    if ([confirm runModal] != NSAlertFirstButtonReturn) {
        [NSApp terminate:nil];
        return;
    }

    GGLog([NSString stringWithFormat:@"Launching %@ %@", self.deployScript, target]);
    NSRect frame = NSMakeRect(0, 0, 760, 480);
    NSWindow *window = [[NSWindow alloc] initWithContentRect:frame styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable) backing:NSBackingStoreBuffered defer:NO];
    window.title = @"Golden Gate Hybrid Deployment";
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(12, 12, 736, 456)];
    scroll.hasVerticalScroller = YES;
    scroll.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    NSTextView *logView = [[NSTextView alloc] initWithFrame:scroll.bounds];
    logView.editable = NO;
    logView.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
    logView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    scroll.documentView = logView;
    window.contentView = [[NSView alloc] initWithFrame:frame];
    [window.contentView addSubview:scroll];
    self.logView = logView;
    self.progressWindow = window;
    [window center];
    [window makeKeyAndOrderFront:nil];

    NSTask *task = [[NSTask alloc] init];
    task.launchPath = @"/bin/bash";
    task.arguments = @[self.deployScript, target];
    NSMutableDictionary *env = [NSMutableDictionary dictionaryWithDictionary:NSProcessInfo.processInfo.environment];
    env[@"PATH"] = @"/usr/bin:/bin:/usr/sbin:/sbin";
    task.environment = env;
    NSPipe *pipe = [NSPipe pipe];
    task.standardOutput = pipe;
    task.standardError = pipe;
    self.task = task;

    pipe.fileHandleForReading.readabilityHandler = ^(NSFileHandle *handle) {
        NSData *data = handle.availableData;
        if (data.length == 0) {
            handle.readabilityHandler = nil;
            return;
        }
        NSString *text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] ?: @"";
        [self appendLog:text];
        GGLog(text);
    };
    task.terminationHandler = ^(NSTask *finished) {
        dispatch_async(dispatch_get_main_queue(), ^{
            int status = finished.terminationStatus;
            [self appendLog:[NSString stringWithFormat:@"\n[deploy-goldengate-hybrid.sh exited with status %d]\n", status]];
            NSAlert *done = [NSAlert new];
            if (status == 0) {
                done.messageText = @"Golden Gate hybrid deployment complete";
                done.informativeText = @"The target volume now contains the Golden Gate rootfs, Tahoe x86_64 kernel/KC, hao-runtime and Tahoe donors.\n\nThis build has not been boot tested. Restart and boot the target with OpenCore.";
            } else {
                done.messageText = @"Golden Gate hybrid deployment failed";
                done.informativeText = [NSString stringWithFormat:@"deploy-goldengate-hybrid.sh exited with status %d. See the log window and /var/log for details.", status];
            }
            [done addButtonWithTitle:@"Quit"];
            [done runModal];
            [NSApp terminate:nil];
        });
    };

    @try {
        [task launch];
    } @catch (NSException *exception) {
        [self appendLog:[NSString stringWithFormat:@"Failed to launch deploy script: %@\n", exception]];
        NSAlert *error = [NSAlert new];
        error.messageText = @"Failed to launch deployment script";
        error.informativeText = exception.description ?: @"Unknown error";
        [error addButtonWithTitle:@"Quit"];
        [error runModal];
        [NSApp terminate:nil];
    }
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    [self startFlow];
}

@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        GGDeployController *controller = [[GGDeployController alloc] init];
        app.delegate = controller;
        [app activateIgnoringOtherApps:YES];
        [app run];
    }
    return 0;
}
