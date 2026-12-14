#include "home.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QtMath>
#include <QVBoxLayout>

#include "origamiclient.h"
#include "prismmark.h"
#include "rail.h"
#include "settings.h"
#include "style.h"

static const QSize kThumb(336, 200);

Thumbs &Thumbs::get() {
    static Thumbs thumbs;
    return thumbs;
}

bool Thumbs::isVideoFile(const QString &path) {
    static const QStringList kVideoExts = {"mp4", "mkv", "webm", "mov", "m4v", "avi"};
    return kVideoExts.contains(QFileInfo(path).suffix().toLower());
}

static bool extractVideoFrame(const QString &videoPath, const QString &outPath) {
    const QFileInfo outInfo(outPath);
    if (!QDir().mkpath(outInfo.absolutePath()))
        return false;
    const QString partPath = outInfo.dir().filePath(
        QStringLiteral(".%1-%2.part.jpg")
            .arg(outInfo.completeBaseName())
            .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()), 0, 16));
    QFile::remove(partPath);

    auto runTool = [&](const QString &exe, const QStringList &args) {
        if (exe.isEmpty())
            return false;
        QProcess proc;
        proc.setStandardInputFile(QProcess::nullDevice());
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(exe, args);
        if (!proc.waitForStarted(2000))
            return false;
        if (!proc.waitForFinished(10000)) {
            proc.kill();
            proc.waitForFinished(1000);
            return false;
        }
        return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0
               && QFileInfo(partPath).size() > 0;
    };

    bool ok = false;
    const QString thumbnailer = QStandardPaths::findExecutable(QStringLiteral("ffmpegthumbnailer"));
    if (!thumbnailer.isEmpty())
        ok = runTool(thumbnailer, {"-i", videoPath, "-o", partPath, "-s", "640", "-q", "8", "-c", "jpeg"});

    if (!ok) {
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (!ffmpeg.isEmpty()) {
            ok = runTool(ffmpeg, {"-nostdin", "-y", "-loglevel", "error", "-ss", "00:00:01",
                                  "-i", videoPath, "-frames:v", "1", "-vf", "scale=640:-1", partPath});
            if (!ok)
                ok = runTool(ffmpeg, {"-nostdin", "-y", "-loglevel", "error",
                                      "-i", videoPath, "-frames:v", "1", "-vf", "scale=640:-1", partPath});
        }
    }

    if (ok) {
        QImageReader check(partPath);
        check.setDecideFormatFromContent(true);
        if (check.canRead()) {
            QFile::remove(outPath);
            if (QFile::rename(partPath, outPath))
                return true;
        }
    }
    QFile::remove(partPath);
    return QFileInfo::exists(outPath) && QFileInfo(outPath).size() > 0;
}

QString Thumbs::resolveVideoThumb(const QString &videoPath, bool extractIfMissing) {
    const QFileInfo info(videoPath);
    if (!info.isFile() || !isVideoFile(videoPath))
        return {};

    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/origami";
    const QString stem = info.completeBaseName();
    static const char *const kSubdirs[] = {"moving", "sources", "video-thumbs"};
    static const char *const kExts[] = {"jpg", "jpeg", "png", "webp"};

    // Look for an already-cached poster (provider thumbs from moving/ or sources/, or extracted video-thumbs/).
    const QString libraryDir = QDir::cleanPath(
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/origami/wallpapers");
    const bool inLibrary = QDir::cleanPath(info.absolutePath()) == libraryDir;
    if (inLibrary) {
        for (const char *sub : kSubdirs) {
            for (const char *ext : kExts) {
                const QString candidate = QStringLiteral("%1/%2/%3.%4").arg(cacheRoot, QLatin1String(sub), stem, QLatin1String(ext));
                if (QFileInfo::exists(candidate))
                    return candidate;
            }
        }
    } else {
        for (const char *sub : {"moving", "sources"}) {
            for (const char *ext : kExts) {
                const QString candidate = QStringLiteral("%1/%2/%3.%4").arg(cacheRoot, QLatin1String(sub), stem, QLatin1String(ext));
                if (QFileInfo::exists(candidate))
                    return candidate;
            }
        }
    }

    QString key = stem;
    if (!inLibrary) {
        const QByteArray sig = QStringLiteral("%1|%2|%3")
                                   .arg(info.canonicalFilePath().isEmpty() ? info.absoluteFilePath() : info.canonicalFilePath())
                                   .arg(info.size())
                                   .arg(info.lastModified().toMSecsSinceEpoch())
                                   .toUtf8();
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(sig, QCryptographicHash::Sha256).toHex().left(16));
        key = stem + "-" + hash;
    }
    const QString target = cacheRoot + "/video-thumbs/" + key + ".jpg";
    if (QFileInfo::exists(target) && QFileInfo(target).size() > 0)
        return target;

    if (!extractIfMissing)
        return {};
    return extractVideoFrame(videoPath, target) ? target : QString();
}

QImage Thumbs::image(const QString &path) {
    if (path.isEmpty())
        return {};
    if (const auto it = m_images.constFind(path); it != m_images.constEnd())
        return it.value();
    if (m_loading.contains(path))
        return {};
    m_loading.insert(path);
    QThreadPool::globalInstance()->start([this, path] {
        const QString source = isVideoFile(path) ? resolveVideoThumb(path, true) : path;
        QImage image;
        if (!source.isEmpty()) {
            QImageReader reader(source);
            reader.setDecideFormatFromContent(true);
            // Decode straight to card size: far cheaper than loading it whole.
            const QSize full = reader.size();
            if (full.isValid())
                reader.setScaledSize(full.scaled(kThumb, Qt::KeepAspectRatioByExpanding));
            image = reader.read();
        }
        QMetaObject::invokeMethod(this, [this, path, image] {
            m_loading.remove(path);
            m_images.insert(path, image);
            emit loaded(path);
        });
    });
    return {};
}

// The theme's picture, or a mosaic of its palette when it has none.
static void paintSwatch(QPainter &p, const QRectF &r, const OrigamiClient::Theme &t, qreal radius) {
    const Style &st = Style::get();
    QPainterPath clip;
    clip.addRoundedRect(r, radius, radius);
    p.save();
    p.setClipPath(clip);
    const QColor bg = t.color("background", st.ground());
    p.fillRect(r, bg);
    const QImage image = Thumbs::get().image(t.preview);
    if (!image.isNull()) {
        const QSizeF s = QSizeF(image.size()).scaled(r.size(), Qt::KeepAspectRatioByExpanding);
        p.drawImage(QRectF(r.center().x() - s.width() / 2, r.center().y() - s.height() / 2, s.width(), s.height()), image);
    } else {
        // Folded paper: triangles in the theme's own colours.
        const QStringList keys = {"accent", "red", "yellow", "green", "blue", "magenta"};
        const int n = int(keys.size());
        const qreal w = r.width() / (n / 2.0);
        for (int i = 0; i < n; ++i) {
            const QColor c = t.color(keys[i], st.spectrum(i));
            const qreal x = r.left() + (i / 2) * w;
            QPolygonF tri;
            if (i % 2 == 0)
                tri << QPointF(x, r.bottom()) << QPointF(x + w, r.bottom()) << QPointF(x + w / 2, r.top() + r.height() * 0.35);
            else
                tri << QPointF(x + w / 2, r.top() + r.height() * 0.35) << QPointF(x + w * 1.5, r.top() + r.height() * 0.35)
                    << QPointF(x + w, r.bottom());
            p.setPen(Qt::NoPen);
            p.setBrush(Style::mix(c, bg, i % 2 ? 0.35 : 0.1));
            p.drawPolygon(tri);
        }
        p.setPen(t.color("foreground", st.ink()));
        p.setFont(st.font(r.height() * 0.2, QFont::Bold));
        p.drawText(r.adjusted(0, r.height() * 0.06, 0, 0), Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("Aa"));
    }
    p.restore();
}

// A row of the palette's main colours.
static void paintPalette(QPainter &p, QPointF at, qreal size, const OrigamiClient::Theme &t) {
    const Style &st = Style::get();
    const QStringList keys = {"background", "foreground", "accent", "red", "yellow", "green", "blue", "magenta"};
    for (int i = 0; i < keys.size(); ++i) {
        p.setPen(QPen(st.line(), 1));
        p.setBrush(t.color(keys[i], st.spectrum(i)));
        p.drawEllipse(QRectF(at.x() + i * (size + 4), at.y(), size, size));
    }
}

UptimeClock::UptimeClock(OrigamiClient *client, QWidget *parent) : Tactile(parent), m_client(client) {
    for (auto &f : m_flip) {
        f = std::make_unique<Spring>(this, 170, 20);
        f->snap(1);
        follow(f.get());
    }
    m_values = m_old = now();
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &UptimeClock::tick);
    connect(client, &OrigamiClient::bootTimeChanged, this, &UptimeClock::tick);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(tr("Awake for"));
}

QList<int> UptimeClock::now() const {
    const QDateTime boot = m_client->bootTime();
    if (!boot.isValid())
        return {-1, -1, -1};
    const qint64 s = qMax<qint64>(0, boot.secsTo(QDateTime::currentDateTime()));
    return {int(s / 86400), int(s / 3600 % 24), int(s / 60 % 60)};
}

void UptimeClock::tick() {
    const QList<int> next = now();
    for (int i = 0; i < 3; ++i)
        if (next[i] != m_values[i]) {
            m_old[i] = m_values[i];
            m_flip[i]->snap(0);
            m_flip[i]->setTarget(1);
        }
    m_values = next;
    update();
    // Wake again just after the next minute turns over, while on screen.
    if (isVisible() && m_client->bootTime().isValid()) {
        const qint64 ms = m_client->bootTime().msecsTo(QDateTime::currentDateTime());
        m_timer.start(int(60000 - ms % 60000) + 50);
    }
}

void UptimeClock::showEvent(QShowEvent *event) {
    Tactile::showEvent(event);
    tick();
}

void UptimeClock::hideEvent(QHideEvent *event) {
    Tactile::hideEvent(event);
    m_timer.stop();
}

void UptimeClock::mouseReleaseEvent(QMouseEvent *event) {
    if (rect().contains(event->position().toPoint()))
        Burst::from(this, event->position());
}

void UptimeClock::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QStringList units = {tr("days", "", qMax(0, m_values[0])), tr("hours", "", qMax(0, m_values[1])),
                               tr("minutes", "", qMax(0, m_values[2]))};
    const qreal gap = 12, labelH = 20, top_ = 26;
    const qreal tileW = qMin<qreal>(96, (width() - 2 * gap) / 3), tileH = qMin<qreal>(height() - top_ - labelH - 30, tileW * 0.95);
    const qreal left = (width() - (3 * tileW + 2 * gap)) / 2;
    const qreal top = top_;
    const qreal rad = qMin<qreal>(st.radius(), 6) + 2;
    p.setPen(st.inkFaint());
    p.setFont(st.font(11, QFont::Bold));
    p.drawText(QRectF(0, 0, width(), 20), Qt::AlignHCenter | Qt::AlignTop, tr("AWAKE FOR"));
    const QLocale locale;
    for (int i = 0; i < 3; ++i) {
        const QRectF tile(left + i * (tileW + gap), top, tileW, tileH);
        const QString text = m_values[i] < 0 ? QStringLiteral("–") : locale.toString(m_values[i]);
        const QString old = m_old[i] < 0 ? QStringLiteral("–") : locale.toString(m_old[i]);
        const qreal t = m_flip[i]->value();
        const qreal mid = tile.center().y();
        st.shadow(p, tile, rad, 0.3);
        const auto half = [&](const QString &digits, bool upper, qreal squash) {
            // One half of a tile, squashed toward the hinge as it turns.
            QRectF h = upper ? QRectF(tile.left(), tile.top(), tile.width(), tile.height() / 2)
                             : QRectF(tile.left(), mid, tile.width(), tile.height() / 2);
            p.save();
            QTransform tr;
            tr.translate(0, mid);
            tr.scale(1, squash);
            tr.translate(0, -mid);
            p.setTransform(tr, true);
            p.setClipRect(h);
            p.setPen(QPen(st.line(), 1));
            p.setBrush(upper ? st.paperHi() : Style::mix(st.paperHi(), st.ink(), st.light() ? 0.03 : 0.06));
            p.drawRoundedRect(tile, rad, rad);
            p.setPen(st.ink());
            p.setFont(st.font(tileH * (digits.size() > 2 ? 0.36 : 0.48), QFont::Bold));
            p.drawText(tile, Qt::AlignCenter, digits);
            p.restore();
        };
        if (t >= 1) {
            half(text, true, 1);
            half(text, false, 1);
        } else {
            // The new top is under the old one; the old top falls toward the
            // hinge, then the new bottom drops over the old bottom.
            half(text, true, 1);
            half(old, false, 1);
            if (t < 0.5)
                half(old, true, 1 - t * 2);
            else
                half(text, false, (t - 0.5) * 2);
        }
        p.setPen(QPen(Style::alpha(st.ground(), 0.6), 1.5));
        p.drawLine(QPointF(tile.left() + 1, mid), QPointF(tile.right() - 1, mid));
        p.setPen(st.inkSoft());
        p.setFont(st.font(12));
        p.drawText(QRectF(tile.left() - gap / 2, tile.bottom() + 6, tile.width() + gap, labelH), Qt::AlignHCenter | Qt::AlignTop,
                   units[i]);
    }
    if (m_client->bootTime().isValid()) {
        p.setPen(st.inkFaint());
        p.setFont(st.font(11));
        p.drawText(QRectF(0, top + tileH + labelH + 6, width(), 18), Qt::AlignHCenter | Qt::AlignTop,
                   tr("Since %1").arg(locale.toString(m_client->bootTime(), QLocale::ShortFormat)));
    }
}

static const qreal kCardW = 168, kCardH = 158, kCardGap = 14, kPad = 8;

ThemeShelf::ThemeShelf(OrigamiClient *client, QWidget *parent) : Tactile(parent), m_client(client) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(tr("Themes"));
    follow(&m_scroll);
    m_spin.setInterval(16);
    connect(&m_spin, &QTimer::timeout, this, [this] {
        m_angle += Style::get().motion() == Motion::Off ? 0 : 4;
        update();
    });
    connect(client, &OrigamiClient::themesChanged, this, &ThemeShelf::sync);
    connect(&Thumbs::get(), &Thumbs::loaded, this, qOverload<>(&QWidget::update));
    sync();
}

void ThemeShelf::sync() {
    const auto &list = m_client->themes().list;
    while (m_lift.size() < list.size()) {
        auto s = std::make_shared<Spring>(this, 380, 24);
        follow(s.get());
        m_lift.append(s);
    }
    while (m_lift.size() > list.size())
        m_lift.removeLast();
    for (int i = 0; i < list.size(); ++i) {
        const bool on = list[i].current || list[i].id == m_client->applying();
        m_lift[i]->setTarget(on ? 1 : i == m_hot ? 0.6 : 0);
        if (list[i].current && !hasFocus())
            m_focus = i;
    }
    m_focus = qBound(0, m_focus, qMax(0, int(list.size()) - 1));
    if (m_client->applying().isEmpty())
        m_spin.stop();
    else if (!m_spin.isActive())
        m_spin.start();
    scrollTo(qBound<qreal>(0, m_scroll.target(), maxScroll()), false);
    update();
}

qreal ThemeShelf::maxScroll() const {
    const qreal content = m_client->themes().list.size() * (kCardW + kCardGap) - kCardGap + 2 * kPad;
    return qMax<qreal>(0, content - width());
}

void ThemeShelf::scrollTo(qreal x, bool animate) {
    x = qBound<qreal>(0, x, maxScroll());
    if (animate)
        m_scroll.setTarget(x);
    else
        m_scroll.snap(x);
}

void ThemeShelf::reveal(int index) {
    const QRectF r = cardRect(index).translated(m_scroll.value() - m_scroll.target(), 0);
    if (r.left() < kPad)
        scrollTo(m_scroll.target() + r.left() - kPad - 20);
    else if (r.right() > width() - kPad)
        scrollTo(m_scroll.target() + r.right() - width() + kPad + 20);
}

void ThemeShelf::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    scrollTo(m_scroll.target(), false);
}

QRectF ThemeShelf::cardRect(int index) const {
    // Right to left, the first theme sits at the right.
    qreal x = kPad + index * (kCardW + kCardGap) - m_scroll.value();
    if (isRightToLeft())
        x = width() - x - kCardW;
    return QRectF(x, 18, kCardW, kCardH);
}

int ThemeShelf::indexAt(QPointF pos) const {
    for (int i = 0; i < m_client->themes().list.size(); ++i)
        if (cardRect(i).contains(pos))
            return i;
    return -1;
}

void ThemeShelf::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto &themes = m_client->themes();
    if (!themes.omarchy || themes.list.isEmpty()) {
        p.setPen(st.inkSoft());
        p.setFont(st.font(14));
        p.drawText(rect().adjusted(20, 0, -20, 0), Qt::AlignCenter | Qt::TextWordWrap,
                   m_client->status() != OrigamiClient::Status::Ready ? tr("Themes show up once origamid is running.")
                   : !themes.omarchy ? tr("Themes come from Omarchy. More theme sources arrive with the Themes page.")
                                     : tr("Looking for themes…"));
        return;
    }
    const qreal rad = qMin<qreal>(st.radius(), 8) + 2;
    for (int i = 0; i < themes.list.size(); ++i) {
        const auto &t = themes.list[i];
        const qreal lift = m_lift.value(i) ? m_lift[i]->value() : 0;
        QRectF card = cardRect(i).translated(0, -8 * lift);
        if (card.right() < 0 || card.left() > width())
            continue;
        const bool applying = t.id == m_client->applying();
        st.shadow(p, card, rad, 0.15 + 0.5 * lift);
        p.setPen(QPen(t.current ? st.accent() : st.line(), t.current ? 1.5 : 1));
        p.setBrush(st.paperHi());
        p.drawRoundedRect(card, rad, rad);
        const QRectF pic = card.adjusted(6, 6, -6, -50);
        paintSwatch(p, pic, t, qMax<qreal>(2, rad - 4));
        if (applying) {
            // A paper diamond folding over and over while Omarchy works.
            p.fillRect(pic, Style::alpha(st.ground(), 0.55));
            p.save();
            p.translate(pic.center());
            p.rotate(m_angle);
            const qreal s = 14 * (0.75 + 0.25 * qAbs(qSin(qDegreesToRadians(m_angle * 2))));
            p.setPen(Qt::NoPen);
            p.setBrush(st.accent());
            p.drawPolygon(QPolygonF({QPointF(0, -s), QPointF(s, 0), QPointF(0, s), QPointF(-s, 0)}));
            p.setBrush(Style::mix(st.accent(), Qt::black, 0.3));
            p.drawPolygon(QPolygonF({QPointF(0, -s), QPointF(s, 0), QPointF(0, 0)}));
            p.restore();
        }
        if (t.current) {
            // The accent dog-ear of the theme being worn.
            const qreal e = 22;
            QPolygonF ear({QPointF(card.right() - e, card.top()), QPointF(card.right(), card.top()), QPointF(card.right(), card.top() + e)});
            p.setPen(Qt::NoPen);
            p.setBrush(st.accent());
            p.drawPolygon(ear);
        }
        p.setPen(t.current ? st.ink() : st.inkSoft());
        p.setFont(st.font(13, t.current ? QFont::DemiBold : QFont::Normal));
        const QRectF nameRect(card.left() + 10, pic.bottom() + 6, card.width() - 20, 20);
        p.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(p.font()).elidedText(t.name, Qt::ElideRight, nameRect.width()));
        paintPalette(p, QPointF(card.left() + 10, pic.bottom() + 30), 10, t);
        if (hasFocus() && keyboardFocus() && i == m_focus)
            st.focusRing(p, card, rad);
    }
    // Fade the ends, to show there's more to scroll to.
    const QColor ground = st.paper();
    if (m_scroll.value() > 1) {
        QLinearGradient g(0, 0, 28, 0);
        g.setColorAt(0, ground);
        g.setColorAt(1, Style::alpha(ground, 0));
        p.fillRect(QRectF(0, 0, 28, height()), isRightToLeft() ? QBrush(Qt::NoBrush) : QBrush(g));
    }
    if (m_scroll.value() < maxScroll() - 1) {
        QLinearGradient g(width() - 28, 0, width(), 0);
        g.setColorAt(0, Style::alpha(ground, 0));
        g.setColorAt(1, ground);
        p.fillRect(QRectF(width() - 28, 0, 28, height()), isRightToLeft() ? QBrush(Qt::NoBrush) : QBrush(g));
    }
}

void ThemeShelf::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_pressed = indexAt(event->position());
    m_pressPos = event->position();
    m_pressScroll = m_scroll.target();
    m_dragging = false;
}

void ThemeShelf::mouseMoveEvent(QMouseEvent *event) {
    if (event->buttons() & Qt::LeftButton) {
        const qreal dx = event->position().x() - m_pressPos.x();
        if (!m_dragging && qAbs(dx) > 6)
            m_dragging = true;
        if (m_dragging)
            scrollTo(m_pressScroll + (isRightToLeft() ? dx : -dx), false);
        return;
    }
    const int hit = indexAt(event->position());
    if (hit != m_hot) {
        m_hot = hit;
        setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        sync();
    }
}

void ThemeShelf::mouseReleaseEvent(QMouseEvent *event) {
    const int hit = indexAt(event->position());
    if (!m_dragging && hit >= 0 && hit == m_pressed) {
        m_focus = hit;
        const auto &t = m_client->themes().list[hit];
        if (!t.current)
            m_client->setTheme(t.id);
    }
    m_dragging = false;
    m_pressed = -1;
}

void ThemeShelf::wheelEvent(QWheelEvent *event) {
    const QPoint d = event->angleDelta();
    const int step = qAbs(d.x()) > qAbs(d.y()) ? d.x() : d.y();
    if (maxScroll() <= 0) {
        event->ignore();
        return;
    }
    scrollTo(m_scroll.target() - step * 0.9);
    event->accept();
}

void ThemeShelf::keyPressEvent(QKeyEvent *event) {
    const int n = int(m_client->themes().list.size());
    if (n == 0) {
        Tactile::keyPressEvent(event);
        return;
    }
    const bool rtl = isRightToLeft();
    switch (event->key()) {
    case Qt::Key_Left:
        m_focus = qBound(0, m_focus + (rtl ? 1 : -1), n - 1);
        break;
    case Qt::Key_Right:
        m_focus = qBound(0, m_focus + (rtl ? -1 : 1), n - 1);
        break;
    case Qt::Key_Home:
        m_focus = 0;
        break;
    case Qt::Key_End:
        m_focus = n - 1;
        break;
    case Qt::Key_Space:
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!m_client->themes().list[m_focus].current)
            m_client->setTheme(m_client->themes().list[m_focus].id);
        return;
    default:
        Tactile::keyPressEvent(event);
        return;
    }
    reveal(m_focus);
    update();
}

void ThemeShelf::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    m_hot = -1;
    sync();
}

ThemeNow::ThemeNow(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->addStretch(1);
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    auto *every = new PaperButton(tr("Every theme"));
    connect(every, &PaperButton::clicked, this, &ThemeNow::browse);
    row->addWidget(every);
    row->addSpacing(8);
    auto *surprise = new PaperButton(tr("Surprise me"));
    surprise->setAccessibleName(tr("Put on a theme at random"));
    row->addWidget(surprise);
    col->addLayout(row);
    connect(surprise, &PaperButton::clicked, this, [this] {
        QList<QString> others;
        for (const auto &t : m_client->themes().list)
            if (!t.current)
                others << t.id;
        if (!others.isEmpty())
            m_client->setTheme(others.at(QRandomGenerator::global()->bounded(int(others.size()))));
    });
    const auto refresh = [this, surprise] {
        surprise->setVisible(m_client->themes().omarchy && m_client->themes().list.size() > 1);
        update();
    };
    connect(client, &OrigamiClient::themesChanged, this, refresh);
    connect(&Thumbs::get(), &Thumbs::loaded, this, qOverload<>(&QWidget::update));
    refresh();
}

void ThemeNow::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const OrigamiClient::Theme *on = nullptr;
    for (const auto &t : m_client->themes().list)
        if (t.current)
            on = &t;
    p.setPen(st.inkFaint());
    p.setFont(st.font(11, QFont::Bold));
    const bool rtl = isRightToLeft();
    p.drawText(QRectF(0, 0, width(), 20), Qt::AlignLeft | Qt::AlignTop, tr("WEARING"));
    if (!on) {
        p.setPen(st.inkSoft());
        p.setFont(st.font(15, QFont::DemiBold));
        p.drawText(QRectF(0, 26, width(), 30), Qt::AlignLeft | Qt::AlignVCenter,
                   m_client->themes().omarchy ? m_client->themes().current : tr("No Omarchy theme"));
        return;
    }
    const qreal h = qMin<qreal>(height() - 30, 110);
    QRectF pic(0, 26, h * 1.6, h);
    if (rtl)
        pic.moveRight(width());
    st.shadow(p, pic, 6, 0.4);
    paintSwatch(p, pic, *on, qMin<qreal>(st.radius(), 8) + 2);
    QRectF text = rtl ? QRectF(0, 26, pic.left() - 18, h) : QRectF(pic.right() + 18, 26, width() - pic.right() - 18, h);
    p.setPen(st.ink());
    p.setFont(st.font(22, QFont::Bold));
    p.drawText(text.adjusted(0, 4, 0, 0), Qt::AlignLeft | Qt::AlignTop,
               QFontMetricsF(p.font()).elidedText(on->name, Qt::ElideRight, text.width()));
    p.setPen(st.inkSoft());
    p.setFont(st.font(13));
    p.drawText(text.adjusted(0, 38, 0, 0), Qt::AlignLeft | Qt::AlignTop,
               on->light ? (on->user ? tr("Light · installed by you") : tr("Light · comes with Omarchy"))
                         : (on->user ? tr("Dark · installed by you") : tr("Dark · comes with Omarchy")));
    const qreal dots = 8 * 14 - 4;
    paintPalette(p, QPointF(rtl ? text.right() - dots : text.left(), text.top() + 66), 10, *on);
}

// ------------------------------------------------------------- QuickTiles

static const qreal kTileH = 102, kTileGap = 12, kTileMinW = 148;

QuickTiles::QuickTiles(Settings *settings, OrigamiClient *client, QWidget *parent)
    : Tactile(parent), m_settings(settings), m_client(client) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    connect(settings, &Settings::changed, this, qOverload<>(&QWidget::update));
    connect(client, &OrigamiClient::modulesChanged, this, qOverload<>(&QWidget::update));
    connect(client, &OrigamiClient::themesChanged, this, qOverload<>(&QWidget::update));
}

QStringList QuickTiles::ids() const { return {"bar", "spotlight", "frames", "glass", "themes", "kill"}; }

int QuickTiles::columns(int w) const {
    const int fit = qBound(1, int((w + kTileGap) / (kTileMinW + kTileGap)), int(ids().size()));
    return fit == 4 || fit == 5 ? 3 : fit;
}

int QuickTiles::heightForWidth(int w) const {
    const int rows = (int(ids().size()) + columns(w) - 1) / columns(w);
    return int(rows * kTileH + (rows - 1) * kTileGap + 4);
}

QSize QuickTiles::sizeHint() const { return {int(ids().size() * (kTileMinW + kTileGap)), heightForWidth(width() > 0 ? width() : 900)}; }

QRectF QuickTiles::tileRect(int index) const {
    const int cols = columns(width());
    const qreal w = (width() - (cols - 1) * kTileGap) / cols;
    const int row = index / cols, col = index % cols;
    qreal x = col * (w + kTileGap);
    if (isRightToLeft())
        x = width() - x - w;
    return QRectF(x, row * (kTileH + kTileGap) + 2, w, kTileH);
}

int QuickTiles::at(QPointF pos) const {
    for (int i = 0; i < ids().size(); ++i)
        if (tileRect(i).contains(pos))
            return i;
    return -1;
}

QString QuickTiles::state(const QString &id) const {
    const auto onOff = [this](const char *module) { return m_client->module(QString::fromLatin1(module)).enabled; };
    if (id == "kill")
        return tr("Disable until enabled");
    if (id == "bar") {
        if (!onOff("origami.bar"))
            return tr("Off");
        const QString style = m_settings->text("bar.style");
        return style == "island" ? tr("On · island") : style == "floating" ? tr("On · floating") : tr("On · strip");
    }
    if (id == "spotlight")
        return onOff("origami.spotlight") ? tr("On · tap Super") : tr("Ctrl + K in Origami");
    if (id == "frames")
        return tr("Gaps %1 · %2 px").arg(m_settings->intValue("frames.gapsIn")).arg(m_settings->intValue("frames.gapsOut"));
    if (id == "glass") {
        if (!m_settings->boolValue("glass.enabled"))
            return tr("Off");
        const QString style = m_settings->text("glass.style");
        return style == "liquid" ? tr("Liquid") : style == "clear" ? tr("Clear") : tr("Frosted");
    }
    if (id == "themes")
        return m_client->themes().omarchy ? tr("%n themes", "", int(m_client->themes().list.size())) : tr("Not on Omarchy");
    return {};
}

void QuickTiles::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QStringList list = ids();
    const QStringList names = {tr("Bar"), tr("Spotlight"), tr("Frames"), tr("Glass"), tr("Themes"), tr("Kill Origami")};
    const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 4), 14);
    const bool rtl = isRightToLeft();
    for (int i = 0; i < list.size(); ++i) {
        const bool hot = i == m_hot || (hasFocus() && keyboardFocus() && i == m_focus);
        QRectF r = tileRect(i).adjusted(1, 1, -1, -1).translated(0, hot ? -2 : 0);
        if (hot)
            st.shadow(p, r, rad, 0.5);
        p.setPen(QPen(hot ? st.inkSoft() : st.line(), 1));
        p.setBrush(hot ? Style::mix(st.paperHi(), st.accent(), 0.06) : st.paperHi());
        p.drawRoundedRect(r, rad, rad);
        // A folded corner, accent when pointed at.
        const qreal f = 12;
        const QPointF corner = rtl ? r.topLeft() : r.topRight();
        const qreal dir = rtl ? 1 : -1;
        p.setPen(Qt::NoPen);
        p.setBrush(hot ? st.accent() : Style::alpha(st.ink(), 0.1));
        p.drawPolygon(QPolygonF({corner + QPointF(dir * f, 0), corner + QPointF(0, f), corner + QPointF(dir * f, f)}));

        QRectF glyph(rtl ? r.right() - 16 - 26 : r.left() + 16, r.top() + 16, 26, 26);
        Rail::glyph(p, list[i], glyph, hot ? st.accent() : st.inkSoft());
        const QRectF text(r.left() + 16, glyph.bottom() + 8, r.width() - 32, r.bottom() - glyph.bottom() - 14);
        p.setPen(st.ink());
        p.setFont(st.font(14, QFont::DemiBold));
        p.drawText(QRectF(text.left(), text.top(), text.width(), 20), Qt::AlignLeft | Qt::AlignVCenter, names[i]);
        p.setPen(st.inkFaint());
        p.setFont(st.font(12));
        p.drawText(QRectF(text.left(), text.top() + 20, text.width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetricsF(p.font()).elidedText(state(list[i]), Qt::ElideRight, text.width()));
    }
}

void QuickTiles::mouseMoveEvent(QMouseEvent *event) {
    const int hot = at(event->position());
    if (hot != m_hot) {
        m_hot = hot;
        setCursor(hot >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void QuickTiles::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    m_hot = -1;
    update();
}

void QuickTiles::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    const int i = at(event->position());
    if (i >= 0) {
        Burst::from(this, tileRect(i).center());
        emit chosen(ids()[i]);
    }
}

void QuickTiles::keyPressEvent(QKeyEvent *event) {
    const int n = int(ids().size());
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Right: {
        const int step = (event->key() == Qt::Key_Right) != isRightToLeft() ? 1 : -1;
        m_focus = (m_focus + step + n) % n;
        update();
        return;
    }
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        emit chosen(ids()[m_focus]);
        return;
    default:
        Tactile::keyPressEvent(event);
    }
}
