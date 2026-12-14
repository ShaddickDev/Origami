#include "flyoutview.h"

#include <QFontMetricsF>
#include <QKeyEvent>
#include <algorithm>
#include <QPainter>
#include <QPainterPath>

#include "home.h"
#include "style.h"

static constexpr qreal kCardW = 220, kCardH = 138, kGap = 18, kTop = 74;

FlyoutView::FlyoutView(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_TranslucentBackground);
    setAccessibleName(tr("Flyout picker"));
    connect(&m_slide, &Spring::changed, this, qOverload<>(&QWidget::update));
    connect(&Thumbs::get(), &Thumbs::loaded, this, qOverload<>(&QWidget::update));
    connect(client, &OrigamiClient::themesChanged, this, &FlyoutView::rebuild);
    connect(client, &OrigamiClient::savedWallpapersChanged, this, &FlyoutView::rebuild);
    rebuild();
}

void FlyoutView::open(Tab tab) {
    m_client->refreshThemes();
    m_client->refreshSavedWallpapers();
    m_tab = tab;
    rebuild();
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].current)
            m_chosen = i;
    m_slide.snap(m_chosen);
    setFocus();
    update();
}

void FlyoutView::setTab(Tab tab) {
    if (tab == m_tab)
        return;
    m_tab = tab;
    m_chosen = 0;
    rebuild();
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].current)
            m_chosen = i;
    m_slide.snap(m_chosen);
    update();
}

void FlyoutView::rebuild() {
    const QString was = m_chosen >= 0 && m_chosen < m_items.size() ? m_items[m_chosen].id : QString();
    m_items.clear();
    if (m_tab == Themes) {
        for (const auto &t : m_client->themes().list)
            m_items << Item{t.id, t.name, t.preview, t.current};
    } else {
        for (const auto &s : m_client->savedWallpapers())
            m_items << Item{s.file, s.id, s.previewPath(), s.current};
    }
    m_chosen = 0;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].id == was)
            m_chosen = i;
    update();
}

void FlyoutView::choose(int index) {
    if (m_items.isEmpty())
        return;
    m_chosen = qBound(0, index, int(m_items.size()) - 1);
    m_slide.setTarget(m_chosen);
    setAccessibleDescription(m_items[m_chosen].name);
    update();
}

void FlyoutView::use() {
    if (m_items.isEmpty())
        return;
    const Item &it = m_items[m_chosen];
    if (!it.current) {
        if (m_tab == Themes)
            m_client->setTheme(it.id);
        else
            m_client->useSavedWallpaper(it.id);
    }
    emit finished();
}

QImage FlyoutView::picture(const QString &path) {
    if (path.isEmpty())
        return {};
    return Thumbs::get().image(path);
}

QRectF FlyoutView::tabRect(int tab) const {
    const Style &st = Style::get();
    const QRectF panel = QRectF(rect()).adjusted(8, 6, -8, -12);
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    const QFontMetricsF fm(st.font(15, QFont::Bold));
    const QString names[2] = {tr("Themes"), tr("Wallpapers")};
    qreal x = rtl ? panel.right() - 26 : panel.left() + 26;
    for (int t = 0; t < 2; ++t) {
        const qreal w = fm.horizontalAdvance(names[t]);
        const QRectF r(rtl ? x - w : x, panel.top() + 18, w, 24);
        if (t == tab)
            return r;
        x += rtl ? -(w + 22) : w + 22;
    }
    return {};
}

QRectF FlyoutView::cardRect(int index) const {
    // The chosen card sits in the middle; the strip slides as it changes.
    const qreal step = kCardW + kGap;
    qreal x = width() / 2.0 - kCardW / 2 + (index - m_slide.value()) * step;
    if (layoutDirection() == Qt::RightToLeft)
        x = width() - x - kCardW;
    return QRectF(x, kTop, kCardW, kCardH);
}

void FlyoutView::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF panel = QRectF(rect()).adjusted(8, 6, -8, -12);
    const qreal radius = st.radius();
    st.shadow(p, panel, radius, 0.3);
    p.setPen(QPen(st.line(), 1));
    p.setBrush(st.paper());
    p.drawRoundedRect(panel, radius, radius);

    // The two tabs, and what the keys do.
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    p.setFont(st.font(15, QFont::Bold));
    const QString names[2] = {tr("Themes"), tr("Wallpapers")};
    qreal x = rtl ? panel.right() - 26 : panel.left() + 26;
    qreal tabsEnd = 0;
    for (int t = 0; t < 2; ++t) {
        const qreal w = p.fontMetrics().horizontalAdvance(names[t]);
        const QRectF r(rtl ? x - w : x, panel.top() + 18, w, 24);
        p.setPen(t == m_tab ? st.ink() : st.inkFaint());
        p.drawText(r, Qt::AlignCenter, names[t]);
        if (t == m_tab) {
            p.setPen(Qt::NoPen);
            p.setBrush(st.accent());
            p.drawRoundedRect(QRectF(r.left(), r.bottom() + 3, r.width(), 3), 1.5, 1.5);
        }
        x += rtl ? -(w + 22) : w + 22;
    }
    tabsEnd = rtl ? panel.right() - x : x - panel.left();
    p.setFont(st.font(12));
    p.setPen(st.inkFaint());
    // After the tabs, at the far end; trailing alignment mirrors by itself.
    const qreal room = panel.width() - tabsEnd - 26 - 12;
    const QRectF hint(rtl ? panel.left() + 26 : panel.right() - 26 - room, panel.top() + 18, room, 24);
    const QString keys = tr("Arrows to look · Enter to put on · Tab for %1 · Esc to close")
                             .arg(m_tab == Themes ? tr("wallpapers") : tr("themes"));
    p.drawText(hint, Qt::AlignTrailing | Qt::AlignVCenter, p.fontMetrics().elidedText(keys, Qt::ElideRight, int(room)));

    p.save();
    QPainterPath clip;
    clip.addRoundedRect(panel.adjusted(1, 1, -1, -1), radius, radius);
    p.setClipPath(clip);
    if (m_items.isEmpty()) {
        p.setPen(st.inkSoft());
        p.setFont(st.font(14));
        p.drawText(QRectF(panel.left(), kTop, panel.width(), kCardH), Qt::AlignCenter | Qt::TextWordWrap,
                   m_tab == Themes ? tr("No themes to show. Is origamid running?")
                                   : tr("No downloaded wallpapers yet. Pick some on Origami's Wallpapers page."));
    }
    for (int i = 0; i < m_items.size(); ++i) {
        QRectF r = cardRect(i);
        if (r.right() < panel.left() - kCardW || r.left() > panel.right() + kCardW)
            continue;
        const bool on = i == m_chosen;
        const qreal grow = on ? 8 : 0;
        r = r.adjusted(-grow, -grow * 0.6, grow, grow * 0.6);
        st.shadow(p, r, radius, on ? 0.25 : 0.1);
        QPainterPath card;
        card.addRoundedRect(r, radius, radius);
        p.save();
        p.setClipPath(card, Qt::IntersectClip);
        const QImage pic = picture(m_items[i].picture);
        if (pic.isNull() && m_tab == Themes) {
            // No picture: the theme's own colours, its background with a
            // band of its palette.
            const auto t = std::find_if(m_client->themes().list.begin(), m_client->themes().list.end(),
                                        [&](const OrigamiClient::Theme &th) { return th.id == m_items[i].id; });
            if (t != m_client->themes().list.end()) {
                p.fillRect(r, t->color("background", st.paperHi()));
                const char *keys[] = {"accent", "red", "yellow", "green", "blue", "magenta"};
                const qreal bw = r.width() / 6;
                for (int k = 0; k < 6; ++k)
                    p.fillRect(QRectF(r.left() + k * bw, r.bottom() - r.height() * 0.32, bw + 1, r.height() * 0.32),
                               t->color(keys[k], st.accent()));
                p.setPen(t->color("foreground", st.ink()));
                p.setFont(st.font(26, QFont::Bold));
                p.drawText(QRectF(r.left(), r.top(), r.width(), r.height() * 0.68), Qt::AlignCenter, QStringLiteral("Aa"));
            } else {
                p.fillRect(r, st.paperHi());
            }
        } else if (pic.isNull()) {
            p.fillRect(r, st.paperHi());
        } else {
            const QSizeF s = QSizeF(pic.size()).scaled(r.size(), Qt::KeepAspectRatioByExpanding);
            p.drawImage(QRectF(r.center() - QPointF(s.width() / 2, s.height() / 2), s), pic, pic.rect());
        }
        if (!on)
            p.fillRect(r, Style::alpha(st.paper(), 0.35));
        p.restore();
        if (on) {
            p.setPen(QPen(st.accent(), 3));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, radius, radius);
        }
        p.setPen(on ? st.ink() : st.inkSoft());
        p.setFont(st.font(13, on ? QFont::DemiBold : QFont::Normal));
        QString name = m_items[i].name;
        if (m_items[i].current)
            name = tr("%1 · in use").arg(name);
        p.drawText(QRectF(r.left(), r.bottom() + 8, r.width(), 22), Qt::AlignHCenter | Qt::AlignTop,
                   p.fontMetrics().elidedText(name, Qt::ElideRight, int(r.width())));
    }
    p.restore();
}

void FlyoutView::keyPressEvent(QKeyEvent *event) {
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    switch (event->key()) {
    case Qt::Key_Left:
        choose(m_chosen + (rtl ? 1 : -1));
        return;
    case Qt::Key_Right:
        choose(m_chosen + (rtl ? -1 : 1));
        return;
    case Qt::Key_Home:
        choose(0);
        return;
    case Qt::Key_End:
        choose(int(m_items.size()) - 1);
        return;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        setTab(m_tab == Themes ? Wallpapers : Themes);
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        use();
        return;
    case Qt::Key_Escape:
        emit finished();
        return;
    default:
        QWidget::keyPressEvent(event);
    }
}

void FlyoutView::mouseReleaseEvent(QMouseEvent *event) {
    for (int t = 0; t < 2; ++t) {
        if (tabRect(t).adjusted(-6, -6, 6, 8).contains(event->position())) {
            setTab(t == 0 ? Themes : Wallpapers);
            return;
        }
    }
    for (int i = 0; i < m_items.size(); ++i)
        if (cardRect(i).contains(event->position())) {
            if (i == m_chosen)
                use();
            else
                choose(i);
            return;
        }
}

void FlyoutView::wheelEvent(QWheelEvent *event) {
    const int d = event->angleDelta().y() + event->angleDelta().x();
    if (d != 0)
        choose(m_chosen + (d < 0 ? 1 : -1));
}
