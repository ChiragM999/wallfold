// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#import <AppKit/AppKit.h>

namespace wallfold {

class MacSetter final : public Setter {
public:
    void apply(const QString &path) override
    {
        @autoreleasepool {
            NSURL *url = [NSURL fileURLWithPath:path.toNSString()];
            NSArray<NSScreen *> *screens = [NSScreen screens];
            if (!screens.count)
                throw std::runtime_error("macos: no active screens");
            QStringList failures;
            for (NSScreen *screen in screens) {
                NSError *error = nil;
                if (![[NSWorkspace sharedWorkspace] setDesktopImageURL:url forScreen:screen
                                                               options:@{} error:&error]) {
                    failures << QString::fromNSString(screen.localizedName) + ": "
                                + QString::fromNSString(error.localizedDescription);
                }
            }
            if (!failures.isEmpty())
                throw std::runtime_error(("macos: " + failures.join(", ")).toStdString());
        }
    }
};

std::unique_ptr<Setter> platformSetter(const QString &)
{
    return std::make_unique<MacSetter>();
}

} // namespace wallfold
