#include "prismwallpaper.h"

#include <QString>

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == "--wallpaper-render")
            return renderPrismStill(argc, argv);
        if (arg == "--mark-render")
            return renderPrismMarks(argc, argv);
    }
    return runPrismWallpaper(argc, argv);
}
