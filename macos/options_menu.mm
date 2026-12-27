// The Mac's menu item that opens options.txt, in the place of SDL's Preferences item, which does nothing.
#include "options.h"
#import <AppKit/AppKit.h>

@interface MafiaOptionsMenu : NSObject
@property(copy) NSURL *file;
- (void)open:(id)sender;
@end
@implementation MafiaOptionsMenu
- (void)open:(id)sender {
    mafia::writeOptionsTemplate(self.file.fileSystemRepresentation);
    NSURL *editor = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:@"com.apple.TextEdit"];
    if (!editor) { [NSWorkspace.sharedWorkspace openURL:self.file]; return; }
    [NSWorkspace.sharedWorkspace openURLs:@[self.file] withApplicationAtURL:editor
                            configuration:[NSWorkspaceOpenConfiguration configuration] completionHandler:nil];
}
@end

namespace mafia {
void addOptionsMenu(const std::filesystem::path &file) {
    @autoreleasepool {
        static MafiaOptionsMenu *target;
        NSMenu *app = NSApp.mainMenu.itemArray.firstObject.submenu;
        if (!app) return;
        target = [MafiaOptionsMenu new];
        target.file = [NSURL fileURLWithFileSystemRepresentation:file.c_str() isDirectory:NO relativeToURL:nil];
        NSMenuItem *item = nil;
        for (NSMenuItem *i in app.itemArray)
            if ([i.keyEquivalent isEqualToString:@","]) item = i;
        if (!item) {
            item = [NSMenuItem new];
            item.keyEquivalent = @",";
            [app insertItem:item atIndex:std::min<NSInteger>(1, app.numberOfItems)];
        }
        item.title = @"Open Options File";
        item.target = target;
        item.action = @selector(open:);
    }
}
}
