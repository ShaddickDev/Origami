#include "wallpaperlibrary.h"
#include "wallpaperpage.h"
#include "displaymanager.h"
#include "home.h"
#include "prismmark.h"
#include "style.h"
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDialog>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QBuffer>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QImageReader>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>

namespace {
QString key(const OrigamiClient::SavedWallpaper &wall) { return QFileInfo(wall.file).fileName(); }
bool moving(const QString &file) {
    return Thumbs::isVideoFile(file);
}
QString folder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/origami/wallpapers";
}
}

WallpaperLibrary::WallpaperLibrary(OrigamiClient *client, QWidget *parent, const QString &config)
    : QWidget(parent), m_client(client) {
    m_path = (config.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/origami" : config)
             + "/wallpaper-library.json";
    QFile meta(m_path);
    if (meta.open(QIODevice::ReadOnly))
        m_meta = QJsonDocument::fromJson(meta.readAll()).object();
    setAcceptDrops(true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    auto *top = new QHBoxLayout;
    m_filter = paperField(tr("Search by name or source"), this);
    m_filter->setClearButtonEnabled(true);
    top->addWidget(m_filter, 1);
    m_add = new PaperButton(tr("Import pictures…"), true);
    top->addWidget(m_add);
    layout->addLayout(top);
    m_scope = new ChipRow;
    m_scope->setObjectName("libraryFilter");
    m_scope->setChips({{"all", tr("All")}, {"favourites", tr("Favourites")}, {"local", tr("Imported")},
                       {"downloads", tr("Downloads")}, {"motion", tr("Videos")}});
    m_scope->setCurrent("all");
    layout->addWidget(m_scope, 0, Qt::AlignLeft);
    m_note = new Ink({}, 13, QFont::Normal, Ink::Soft);
    m_note->setWordWrap(true);
    layout->addWidget(m_note);

    // Selection bar shown when user Ctrl+clicks individual wallpapers
    m_selBar = new Card(this);
    auto *selRow = new QHBoxLayout(m_selBar);
    selRow->setContentsMargins(14, 10, 14, 10);
    selRow->setSpacing(10);
    m_selCount = new Ink({}, 13, QFont::DemiBold, Ink::Strong, m_selBar);
    selRow->addWidget(m_selCount, 1);
    m_selClear = new PaperButton(tr("Clear selection"), false, m_selBar);
    m_selCreate = new PaperButton(tr("Create & apply theme"), true, m_selBar);
    selRow->addWidget(m_selClear);
    selRow->addWidget(m_selCreate);
    m_selBar->hide();
    layout->addWidget(m_selBar);
    connect(m_selClear, &PaperButton::clicked, this, [this] {
        m_selected.clear();
        refresh();
    });
    connect(m_selCreate, &PaperButton::clicked, this, &WallpaperLibrary::createThemeFromSelected);

    m_grid = new TileGrid;
    layout->addWidget(m_grid);
    m_theme = new PaperButton(tr("Create and apply a theme from saved pictures"));
    m_theme->setObjectName("libraryTheme");
    layout->addWidget(m_theme, 0, Qt::AlignLeft);
    connect(m_scope, &ChipRow::picked, this, [this](const QString &id) {
        m_scope->setCurrent(id);
        refresh();
    });
    connect(m_filter, &QLineEdit::textChanged, this, &WallpaperLibrary::refresh);
    connect(m_add, &PaperButton::clicked, this, &WallpaperLibrary::importFiles);
    connect(m_theme, &PaperButton::clicked, this, [this] {
        m_client->makeTheme("downloaded", true);
        m_theme->setEnabled(!m_client->makingTheme());
    });
    connect(client, &OrigamiClient::themeMade, this, [this](const QString &id, bool ok, const QString &err) {
        if (ok) {
            m_selected.clear();
            emit said(tr("Created and applied theme %1.").arg(id), false);
        } else if (!err.isEmpty()) {
            emit said(err, true);
        }
        refresh();
    });
    connect(client, &OrigamiClient::savedWallpapersChanged, this, &WallpaperLibrary::refresh);
    // The theme switcher and timed slides can change the background outside this window.
    auto *watch = new QFileSystemWatcher(this);
    const auto current = QDir::homePath() + "/.local/state/omarchy/current";
    if (QDir(current).exists()) watch->addPath(current);
    auto *delay = new QTimer(this);
    delay->setSingleShot(true);
    connect(watch, &QFileSystemWatcher::directoryChanged, this, [delay] { delay->start(250); });
    connect(delay, &QTimer::timeout, this, [this] { if (isVisible()) m_client->refreshSavedWallpapers(); });
    refresh();
}

void WallpaperLibrary::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    m_client->refreshSavedWallpapers();
}

QString WallpaperLibrary::label(const Saved &wall) const {
    return m_meta.value(key(wall)).toObject().value("name").toString(QFileInfo(wall.file).completeBaseName());
}

bool WallpaperLibrary::save(const QJsonObject &data) {
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile out(m_path);
    const auto bytes = QJsonDocument(data).toJson();
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        emit said(tr("Could not save library details."), true);
        return false;
    }
    m_meta = data;
    return true;
}

void WallpaperLibrary::refresh() {
    const QString scope = m_scope->current(), query = m_filter->text().trimmed();
    auto saved = m_client->savedWallpapers();
    std::stable_partition(saved.begin(), saved.end(), [](const Saved &w) { return w.current; });
    m_grid->clear();
    for (const auto &wall : saved) {
        const auto file = key(wall);
        const bool favourite = m_meta.value(file).toObject().value("favourite").toBool();
        const bool local = file.startsWith("local-");
        if ((scope == "favourites" && !favourite) || (scope == "local" && !local) ||
            (scope == "downloads" && local) || (scope == "motion" && !moving(file)) ||
            !(label(wall) + " " + file + " " + wall.page).contains(query, Qt::CaseInsensitive))
            continue;
        auto *tile = new WallTile(wall.id, wall.previewPath());
        tile->setCaption((favourite ? QStringLiteral("★  ") : QString()) + (moving(file) ? QStringLiteral("▶  ") : QString()) + label(wall));
        tile->setCurrent(wall.current);
        tile->setBusy(m_client->settingWallpaper() == wall.id);
        tile->setSelectedIndex(m_selected.indexOf(wall.file) + 1);
        tile->setToolTip(label(wall));
        tile->setAccessibleName(label(wall));
        connect(tile, &WallTile::picked, this, [this, wall] { preview(wall); });
        connect(tile, &WallTile::toggleSelected, this, [this, wall] { toggleSelected(wall.file); });
        connect(tile, &WallTile::forget, this, [this, wall] { remove(wall); });
        m_grid->add(tile);
    }
    const auto count = m_grid->tiles().size();
    m_note->setText(saved.isEmpty() ? tr("Drop pictures here, import from your computer or save a wallpaper from Discover.")
        : count == 0 ? tr("No matches. Try another filter or clear the search.")
        : tr("Showing %1 of %2. Click to preview, or Ctrl+click wallpapers to select them for a custom theme.").arg(count).arg(saved.size()));
    m_theme->setVisible(!saved.isEmpty() && m_selected.isEmpty() && scope == "all" && query.isEmpty());
    m_theme->setEnabled(!m_client->makingTheme());
    updateSelectionBar();
}

void WallpaperLibrary::toggleSelected(const QString &file) {
    if (moving(QFileInfo(file).fileName())) {
        emit said(tr("Select still wallpaper images (JPG, PNG or WebP) to extract a theme palette."), true);
        return;
    }
    if (m_selected.contains(file))
        m_selected.removeAll(file);
    else
        m_selected.append(file);
    refresh();
}

void WallpaperLibrary::updateSelectionBar() {
    if (!m_selBar)
        return;
    const int n = m_selected.size();
    m_selBar->setVisible(n > 0);
    if (n > 0) {
        m_selCount->setText(tr("%1 wallpaper(s) selected · First image sets the Matugen palette").arg(n));
        m_selCreate->setEnabled(!m_client->makingTheme());
    }
}

void WallpaperLibrary::createThemeFromSelected() {
    if (m_selected.isEmpty() || m_client->makingTheme())
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this,
        tr("Create theme from selected wallpapers"),
        tr("Theme name (Matugen downloads automatically if needed and can be removed safely):"),
        QLineEdit::Normal,
        tr("My Selected Theme"),
        &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    m_client->makeThemeFromFiles(name, m_selected, false, true);
    m_selCreate->setEnabled(false);
    emit said(tr("Creating theme %1 with Matugen…").arg(name), false);
}

void WallpaperLibrary::remove(const Saved &wall) {
    if (wall.current) {
        emit said(tr("Choose another background before removing this one."), true);
        return;
    }
    if (QMessageBox::question(this, tr("Remove wallpaper"), tr("Delete this copy from the library? Your original file stays where it is."),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
        m_client->forgetWallpaper(QFileInfo(wall.file).completeBaseName());
}

void WallpaperLibrary::preview(const Saved &wall) {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("wallpaperPreview");
    dialog->setWindowTitle(label(wall));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(14);
    const auto file = key(wall);
    const bool video = moving(file);
    if (video) {
        auto *image = new QLabel(dialog);
        image->setAlignment(Qt::AlignCenter);
        const QString thumbSrc = wall.previewPath();
        const auto bounds = window()->size().boundedTo(QSize(1100, 850));
        const int maxW = qMax(420, bounds.width() - 110);
        const int maxH = qMax(240, bounds.height() - 260);
        auto showPoster = [image, maxW, maxH](const QString &posterPath, const QImage &fallback) {
            if (!posterPath.isEmpty() && !Thumbs::isVideoFile(posterPath)) {
                QImageReader reader(posterPath);
                reader.setAutoTransform(true);
                const auto size = reader.size();
                if (size.isValid())
                    reader.setScaledSize(size.scaled(maxW, maxH, Qt::KeepAspectRatio));
                const auto pic = reader.read();
                if (!pic.isNull()) {
                    image->setPixmap(QPixmap::fromImage(pic));
                    image->show();
                    return;
                }
            }
            if (!fallback.isNull()) {
                image->setPixmap(QPixmap::fromImage(fallback).scaled(maxW, maxH, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                image->show();
            } else {
                image->hide();
            }
        };
        const QString cached = Thumbs::isVideoFile(thumbSrc) ? Thumbs::resolveVideoThumb(thumbSrc, false) : thumbSrc;
        if (!cached.isEmpty()) {
            showPoster(cached, {});
        } else {
            const QImage pic = Thumbs::get().image(thumbSrc);
            showPoster({}, pic);
            if (pic.isNull()) {
                connect(&Thumbs::get(), &Thumbs::loaded, dialog, [thumbSrc, showPoster](const QString &path) {
                    if (path == thumbSrc)
                        showPoster(Thumbs::resolveVideoThumb(thumbSrc, false), Thumbs::get().image(thumbSrc));
                });
            }
        }
        layout->addWidget(image);
        auto *play = new PaperButton(tr("Preview in video player"));
        layout->addWidget(play, 0, Qt::AlignCenter);
        connect(play, &PaperButton::clicked, dialog, [wall] { QDesktopServices::openUrl(QUrl::fromLocalFile(wall.file)); });
    } else {
        QImageReader reader(wall.file);
        reader.setAutoTransform(true);
        const auto size = reader.size();
        const auto bounds = window()->size().boundedTo(QSize(1100, 850));
        if (size.isValid()) reader.setScaledSize(size.scaled(qMax(420, bounds.width() - 110),
                                                            qMax(240, bounds.height() - 220), Qt::KeepAspectRatio));
        auto *image = new QLabel;
        image->setAlignment(Qt::AlignCenter);
        const auto pic = reader.read();
        if (!pic.isNull())
            image->setPixmap(QPixmap::fromImage(pic));
        else
            image->setText(tr("Preview unavailable"));
        layout->addWidget(image);
        if (size.isValid())
            layout->addWidget(new Ink(tr("%1 × %2 pixels").arg(size.width()).arg(size.height()), 12, QFont::Normal, Ink::Soft));
    }
    auto *naming = new QHBoxLayout;
    auto *name = paperField(tr("Wallpaper name"), dialog);
    name->setText(label(wall));
    name->setMaxLength(120);
    naming->addWidget(name, 1);
    auto *rename = new PaperButton(tr("Rename"));
    rename->setObjectName("renameWallpaper");
    naming->addWidget(rename);
    connect(rename, &PaperButton::clicked, dialog, [this, file, dialog, name] {
        const auto title = name->text().trimmed();
        if (title.isEmpty()) return;
        auto data = m_meta;
        auto entry = data.value(file).toObject();
        entry["name"] = title;
        data[file] = entry;
        if (save(data)) {
            dialog->setWindowTitle(title);
            refresh();
        }
    });
    connect(name, &QLineEdit::returnPressed, rename, &PaperButton::clicked);
    layout->addLayout(naming);
    auto *row = new QHBoxLayout;
    auto *fav = new PaperButton({});
    fav->setObjectName("toggleFavourite");
    auto update = [this, fav, file] {
        fav->setText(m_meta.value(file).toObject().value("favourite").toBool() ? tr("★ Favourited") : tr("☆ Favourite"));
    };
    update();
    connect(fav, &PaperButton::clicked, dialog, [this, file, update] {
        auto data = m_meta;
        auto entry = data.value(file).toObject();
        entry["favourite"] = !entry.value("favourite").toBool();
        data[file] = entry;
        if (save(data)) { update(); refresh(); }
    });
    row->addWidget(fav);
    if (QUrl(wall.page).scheme() == "https") {
        auto *source = new PaperButton(tr("Source"));
        row->addWidget(source);
        connect(source, &PaperButton::clicked, dialog, [wall] { QDesktopServices::openUrl(QUrl(wall.page)); });
    }
    auto *forget = new PaperButton(tr("Remove…"));
    forget->setEnabled(!wall.current);
    row->addWidget(forget);
    connect(forget, &PaperButton::clicked, dialog, [this, dialog, wall] { dialog->close(); remove(wall); });
    row->addStretch();
    auto *close = new PaperButton(tr("Close"));
    row->addWidget(close);
    connect(close, &PaperButton::clicked, dialog, &QDialog::reject);
    auto *apply = new PaperButton(wall.current ? tr("Current background") : tr("Apply"), true);
    apply->setEnabled(!wall.current && m_client->settingWallpaper().isEmpty());
    apply->setObjectName("applyWallpaper");
    row->addWidget(apply);
    connect(apply, &PaperButton::clicked, dialog, [this, dialog, wall] {
        dialog->accept();
        m_client->useSavedWallpaper(wall.file);
    });
    layout->addLayout(row);
    dialog->open();
}

// Use a content key so duplicate imports share one copy, regardless of name.
QString WallpaperLibrary::importPicture(const QString &source, const QString &dir) {
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly) || input.size() > 64 * 1024 * 1024 || !QDir().mkpath(dir)) return {};
    const auto bytes = input.readAll();
    if (input.error() != QFile::NoError) return {};
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const auto format = reader.format().toLower();
    if (format != "jpeg" && format != "png" && format != "webp") return {};
    if (reader.read().isNull()) return {};
    const auto name = "local-" + QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())
                      + "." + (format == "jpeg" ? QString("jpg") : QString::fromLatin1(format));
    const auto path = QDir(dir).filePath(name);
    if (QFileInfo(path).isSymLink()) return {};
    if (QFileInfo::exists(path)) return name;
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) return {};
    return name;
}

void WallpaperLibrary::importFiles() {
    const auto files = QFileDialog::getOpenFileNames(this, tr("Import pictures"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation), tr("Pictures (*.jpg *.jpeg *.png *.webp *.JPG *.JPEG *.PNG *.WEBP)"));
    importPaths(files);
}

void WallpaperLibrary::dragEnterEvent(QDragEnterEvent *event) {
    if (m_add->isEnabled() && event->mimeData()->hasUrls() && (event->possibleActions() & Qt::CopyAction)) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
}

void WallpaperLibrary::dropEvent(QDropEvent *event) {
    QStringList paths;
    for (const auto &url : event->mimeData()->urls())
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) paths << url.toLocalFile();
    if (paths.isEmpty() || !(event->possibleActions() & Qt::CopyAction)) return;
    event->setDropAction(Qt::CopyAction);
    event->accept();
    importPaths(paths);
}

void WallpaperLibrary::importPaths(const QStringList &files) {
    if (files.isEmpty() || !m_add->isEnabled()) return;
    using Names = QMap<QString, QString>;
    auto *watch = new QFutureWatcher<Names>(this);
    m_add->setEnabled(false);
    m_add->setText(tr("Importing…"));
    connect(watch, &QFutureWatcher<Names>::finished, this, [this, watch, count = files.size()] {
        const auto names = watch->result();
        watch->deleteLater();
        auto data = m_meta;
        for (auto i = names.cbegin(); i != names.cend(); ++i) {
            auto entry = data.value(i.key()).toObject();
            if (!entry.contains("name")) entry["name"] = i.value();
            data[i.key()] = entry;
        }
        if (!names.isEmpty()) {
            save(data);
            m_scope->setCurrent("local");
            m_filter->clear();
            m_client->refreshSavedWallpapers();
        }
        m_add->setEnabled(true);
        m_add->setText(tr("Import pictures…"));
        emit said(names.isEmpty() ? tr("No pictures imported. Choose valid JPEG, PNG or WebP files up to 64 MB.")
                                  : tr("%1 library pictures from %2 files. Repeated or unreadable files are skipped.").arg(names.size()).arg(count),
                  names.isEmpty());
    });
    watch->setFuture(QtConcurrent::run([files, dir = folder()] {
        Names names;
        for (const auto &file : files) {
            const auto name = importPicture(file, dir);
            if (!name.isEmpty()) names.insert(name, QFileInfo(file).completeBaseName());
        }
        return names;
    }));
}
