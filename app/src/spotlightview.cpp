#include "spotlightview.h"

#include <QFileInfo>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>

#include "rail.h"
#include "style.h"

static const qreal kWidth = 680, kField = 58, kChips = 38, kRow = 50, kPad = 10;
static const int kMaxRows = 8;

// A prefix and its name. The symbol is isolated as left-to-right text, or
// right-to-left languages would mirror > into <.
static QString chipText(const QString &symbol, const QString &label) {
    return QChar(0x2066) + symbol + QChar(0x2069) + "  " + label;
}

SpotlightView::SpotlightView(Search *search, OrigamiClient *client, Runner *runner, QWidget *parent)
    : Tactile(parent), m_search(search), m_client(client), m_runner(runner) {
    setMouseTracking(true);
    setAttribute(Qt::WA_TranslucentBackground);
    follow(&m_open);
    follow(&m_crease);
    m_field = new QLineEdit(this);
    m_field->setFrame(false);
    m_field->setAttribute(Qt::WA_MacShowFocusRect, false);
    m_field->installEventFilter(this);
    m_field->setPlaceholderText(tr("Search apps, windows, themes, Origami…"));
    m_field->setAccessibleName(tr("Search"));
    const auto restyle = [this] {
        const Style &st = Style::get();
        m_field->setFont(st.font(20));
        m_field->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; color: %1; selection-background-color: %2; }")
                                   .arg(st.ink().name(), st.accent().name()));
        QPalette pal = m_field->palette();
        pal.setColor(QPalette::PlaceholderText, st.inkFaint());
        m_field->setPalette(pal);
        update();
    };
    restyle();
    connect(&Style::get(), &Style::changed, this, restyle);
    connect(m_field, &QLineEdit::textChanged, this, &SpotlightView::refresh);
    connect(search, &Search::filesFound, this, &SpotlightView::refresh);
    m_open.snap(1);
    refresh();
}

int SpotlightView::visibleRows() const { return qMin(kMaxRows, int(m_hits.size())); }

QSize SpotlightView::sizeHint() const {
    // An empty search that found nothing still has a row to say so.
    const qreal rows = qMax(visibleRows(), m_field->text().trimmed().isEmpty() ? 0 : 1);
    return QSize(int(kWidth), int(kPad + kField + kChips + rows * kRow + (rows ? kPad : 0) + kPad));
}

void SpotlightView::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    // The field sits beside the Prism, whichever side that is.
    m_field->setGeometry(int(isRightToLeft() ? kPad + 12 : kPad + 52), int(kPad + 8), int(width() - kPad * 2 - 64), int(kField - 16));
}

QRectF SpotlightView::chipRect(int index) const {
    const auto list = m_search->prefixes();
    const Style &st = Style::get();
    const QFontMetricsF fm(st.font(12, QFont::DemiBold));
    qreal x = kPad + 14;
    for (int i = 0; i < list.size(); ++i) {
        const qreal w = fm.horizontalAdvance(chipText(list[i].symbol, list[i].label)) + 20;
        if (i == index) {
            QRectF r(x, kPad + kField + 4, w, kChips - 12);
            if (isRightToLeft())
                r.moveRight(width() - x);
            return r;
        }
        x += w + 6;
    }
    return {};
}

QRectF SpotlightView::rowRect(int index) const {
    const int at = index - m_top;
    if (at < 0 || at >= kMaxRows)
        return {};
    return QRectF(kPad, kPad + kField + kChips + at * kRow, width() - 2 * kPad, kRow);
}

void SpotlightView::open(const QString &query) {
    m_field->setText(query);
    m_field->setFocus();
    m_field->end(false);
    m_open.snap(0);
    m_open.setTarget(1);
    refresh();
}

void SpotlightView::refresh() {
    const int before = int(m_hits.size());
    m_hits = m_search->find(m_field->text());
    m_current = 0;
    m_top = 0;
    m_crease.snap(0);
    // Rows rise in one after another.
    m_rise.clear();
    for (int i = 0; i < visibleRows(); ++i) {
        auto s = std::make_shared<Spring>(this, 300 - i * 12, 24);
        follow(s.get());
        s->snap(i < before ? 0.6 : 0);
        s->setTarget(1);
        m_rise.append(s);
    }
    emit resized();
    update();
}

void SpotlightView::select(int index) {
    if (m_hits.isEmpty())
        return;
    m_current = qBound(0, index, int(m_hits.size()) - 1);
    if (m_current < m_top)
        m_top = m_current;
    if (m_current >= m_top + kMaxRows)
        m_top = m_current - kMaxRows + 1;
    m_crease.setTarget(m_current - m_top);
    update();
}

void SpotlightView::runRow(int index) {
    if (index < 0 || index >= m_hits.size())
        return;
    const Hit hit = m_hits[index];
    m_search->chosen(hit);
    m_runner->run(hit, m_client);
    Burst::from(this, rowRect(index).center());
    emit finished();
}

bool SpotlightView::eventFilter(QObject *watched, QEvent *event) {
    if (watched != m_field || event->type() != QEvent::KeyPress)
        return false;
    auto *key = static_cast<QKeyEvent *>(event);
    const bool ctrl = key->modifiers() & Qt::ControlModifier;
    switch (key->key()) {
    case Qt::Key_Down:
        select(m_current + 1);
        return true;
    case Qt::Key_Up:
        select(m_current - 1);
        return true;
    case Qt::Key_PageDown:
        select(m_current + kMaxRows);
        return true;
    case Qt::Key_PageUp:
        select(m_current - kMaxRows);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        runRow(m_current);
        return true;
    case Qt::Key_Escape:
        if (m_field->text().isEmpty())
            emit finished();
        else
            m_field->clear();
        return true;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: {
        // Tab steps through the prefixes: everything, then each kind.
        const auto list = m_search->prefixes();
        const int kind = m_search->kindOf(m_field->text());
        int at = -1;
        for (int i = 0; i < list.size(); ++i)
            if (list[i].kind == kind)
                at = i;
        const int n = int(list.size()) + 1;
        const int next = ((at + 1) + (key->key() == Qt::Key_Tab ? 1 : n - 1)) % n - 1;
        const QString rest = kind >= 0 ? m_field->text().mid(1).trimmed() : m_field->text();
        m_field->setText(next < 0 ? rest : list[next].symbol + rest);
        return true;
    }
    default:
        if (ctrl && key->key() >= Qt::Key_1 && key->key() <= Qt::Key_9) {
            runRow(m_top + key->key() - Qt::Key_1);
            return true;
        }
        return false;
    }
}

QIcon SpotlightView::iconFor(const Hit &hit) {
    if (hit.icon.isEmpty() || hit.kind == Hit::Page)
        return {};
    auto it = m_icons.find(hit.icon);
    if (it == m_icons.end()) {
        QIcon icon = QFileInfo(hit.icon).isAbsolute() ? QIcon(hit.icon) : QIcon::fromTheme(hit.icon);
        if (icon.isNull() && hit.kind == Hit::Window)
            icon = QIcon::fromTheme(hit.icon.toLower());
        it = m_icons.insert(hit.icon, icon);
    }
    return it.value();
}

void SpotlightView::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal open = qBound<qreal>(0, m_open.value(), 1.2);
    const qreal rad = qMax<qreal>(st.radius(), 10);
    // The panel unfolds downward from the field.
    const qreal full = height() - 2;
    QRectF panel(1, 1, width() - 2, kField + kPad * 2 + (full - kField - kPad * 2) * qMin<qreal>(open, 1));
    st.shadow(p, panel, rad, 0.9);
    p.setPen(QPen(st.line(), 1));
    p.setBrush(st.paperHi());
    p.drawRoundedRect(panel, rad, rad);
    p.setClipRect(panel);

    // The Prism, then the field.
    static QSvgRenderer prism(QStringLiteral(":/origami.svg"));
    const QRectF mark(kPad + 14, kPad + (kField - 30) / 2, 30, 30);
    prism.render(&p, isRightToLeft() ? QRectF(width() - mark.right(), mark.top(), 30, 30) : mark);
    p.setPen(QPen(st.line(), 1));
    p.drawLine(QPointF(kPad, kPad + kField), QPointF(width() - kPad, kPad + kField));

    // The prefixes, the active one inked in.
    const int kind = m_search->kindOf(m_field->text());
    const auto list = m_search->prefixes();
    for (int i = 0; i < list.size(); ++i) {
        const QRectF r = chipRect(i);
        const bool on = list[i].kind == kind;
        const bool hot = m_hover == -2 - i;
        p.setPen(on ? Qt::NoPen : QPen(hot ? st.inkSoft() : st.line(), 1));
        p.setBrush(on ? st.accent() : hot ? st.paper() : Qt::transparent);
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        p.setFont(st.font(12, QFont::DemiBold));
        p.setPen(on ? st.onAccent() : st.inkSoft());
        p.drawText(r, Qt::AlignCenter, chipText(list[i].symbol, list[i].label));
    }

    if (m_hits.isEmpty()) {
        p.setPen(st.inkFaint());
        p.setFont(st.font(13));
        const QString text = m_field->text().trimmed().isEmpty() || kind == Hit::File ? QString() : tr("Nothing found");
        p.drawText(QRectF(0, kPad + kField + kChips, width(), height() - kField - kChips - kPad), Qt::AlignCenter, text);
        return;
    }

    // The current row: a pulled-out tab with an accent crease, sliding.
    const QRectF first = rowRect(m_top);
    const QRectF tab = first.translated(0, m_crease.value() * kRow).adjusted(4, 2, -4, -2);
    p.setPen(Qt::NoPen);
    p.setBrush(Style::mix(st.paperHi(), st.ink(), st.light() ? 0.06 : 0.08));
    p.drawRoundedRect(tab, qMin<qreal>(rad, 8), qMin<qreal>(rad, 8));
    p.setBrush(st.accent());
    const qreal cx = isRightToLeft() ? tab.right() - 4 : tab.left();
    p.drawRoundedRect(QRectF(cx, tab.top() + 8, 4, tab.height() - 16), 2, 2);

    const auto kindName = [](Hit::Kind k) {
        switch (k) {
        case Hit::App:
            return tr("App");
        case Hit::Page:
            return tr("Origami");
        case Hit::Window:
            return tr("Window");
        case Hit::Theme:
            return tr("Theme");
        case Hit::Command:
            return tr("Command");
        case Hit::File:
            return tr("File");
        case Hit::Calc:
            return tr("Sum");
        }
        return QString();
    };
    for (int i = m_top; i < m_hits.size() && i < m_top + kMaxRows; ++i) {
        const Hit &h = m_hits[i];
        const qreal rise = i - m_top < m_rise.size() ? m_rise[i - m_top]->value() : 1;
        QRectF r = rowRect(i).translated(0, (1 - rise) * 14);
        p.setOpacity(qBound<qreal>(0, rise, 1) * qMin<qreal>(1, open));
        const bool rtl = isRightToLeft();
        // Icon, or a disc with the first letter, or the page's own glyph.
        QRectF ic(r.left() + 18, r.center().y() - 14, 28, 28);
        if (rtl)
            ic.moveRight(r.right() - 18);
        const QIcon icon = iconFor(h);
        if (h.kind == Hit::Page) {
            Rail::glyph(p, h.id, ic.adjusted(4, 4, -4, -4), st.accent());
        } else if (!icon.isNull()) {
            icon.paint(&p, ic.toRect());
        } else {
            p.setPen(Qt::NoPen);
            p.setBrush(h.kind == Hit::Calc ? st.accent() : Style::alpha(st.spectrum(int(qHash(h.title) % 6)), 0.85));
            p.drawEllipse(ic.adjusted(2, 2, -2, -2));
            p.setPen(h.kind == Hit::Calc ? st.onAccent() : st.ground());
            p.setFont(st.font(13, QFont::Bold));
            p.drawText(ic, Qt::AlignCenter, h.kind == Hit::Calc ? QStringLiteral("=") : h.title.left(1).toUpper());
        }
        // Kind, and the Enter or Ctrl+number hint.
        p.setFont(st.font(11, QFont::DemiBold));
        const QString tag = i == m_current ? tr("%1  ↵").arg(kindName(h.kind))
                            : i - m_top < 9 ? tr("%1  Ctrl %2").arg(kindName(h.kind)).arg(i - m_top + 1)
                                            : kindName(h.kind);
        const qreal tagW = QFontMetricsF(p.font()).horizontalAdvance(tag) + 8;
        QRectF tagRect(r.right() - 16 - tagW, r.top(), tagW, r.height());
        if (rtl)
            tagRect.moveLeft(r.left() + 16);
        p.setPen(i == m_current ? st.inkSoft() : st.inkFaint());
        p.drawText(tagRect, Qt::AlignVCenter | Qt::AlignRight, tag);
        // Title and what it is.
        QRectF text(ic.right() + 14, r.top() + 6, tagRect.left() - ic.right() - 26, r.height() - 12);
        if (rtl)
            text = QRectF(tagRect.right() + 12, r.top() + 6, ic.left() - tagRect.right() - 26, r.height() - 12);
        p.setPen(st.ink());
        p.setFont(st.font(h.kind == Hit::Calc ? 17 : 14, i == m_current ? QFont::DemiBold : QFont::Normal));
        const QFontMetricsF tf(p.font());
        p.drawText(QRectF(text.left(), text.top(), text.width(), text.height() / 2 + 2), Qt::AlignLeft | Qt::AlignVCenter,
                   tf.elidedText(h.title, Qt::ElideRight, text.width()));
        p.setPen(st.inkFaint());
        p.setFont(st.font(12));
        const QFontMetricsF sf(p.font());
        p.drawText(QRectF(text.left(), text.center().y() + 1, text.width(), text.height() / 2), Qt::AlignLeft | Qt::AlignVCenter,
                   sf.elidedText(h.subtitle, Qt::ElideRight, text.width()));
    }
    p.setOpacity(1);
}

void SpotlightView::mouseMoveEvent(QMouseEvent *event) {
    int hover = -1;
    for (int i = m_top; i < m_hits.size() && i < m_top + kMaxRows; ++i)
        if (rowRect(i).contains(event->position()))
            hover = i;
    for (int i = 0; i < m_search->prefixes().size(); ++i)
        if (chipRect(i).contains(event->position()))
            hover = -2 - i;
    if (hover != m_hover) {
        m_hover = hover;
        if (hover >= 0)
            select(hover);
        setCursor(hover != -1 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void SpotlightView::mouseReleaseEvent(QMouseEvent *event) {
    for (int i = 0; i < m_search->prefixes().size(); ++i)
        if (chipRect(i).contains(event->position())) {
            const auto p = m_search->prefixes()[i];
            const int kind = m_search->kindOf(m_field->text());
            const QString rest = kind >= 0 ? m_field->text().mid(1).trimmed() : m_field->text();
            m_field->setText(kind == p.kind ? rest : p.symbol + rest);
            m_field->setFocus();
            return;
        }
    for (int i = m_top; i < m_hits.size() && i < m_top + kMaxRows; ++i)
        if (rowRect(i).contains(event->position())) {
            runRow(i);
            return;
        }
}

void SpotlightView::wheelEvent(QWheelEvent *event) {
    select(m_current + (event->angleDelta().y() < 0 ? 1 : -1));
}

SpotlightOverlay::SpotlightOverlay(SpotlightView *view, QWidget *window) : QWidget(window), m_view(view) {
    view->setParent(this);
    connect(&m_fade, &Spring::changed, this, qOverload<>(&QWidget::update));
    connect(&m_fade, &Spring::settled, this, [this] {
        if (!m_open)
            hide();
    });
    connect(view, &SpotlightView::resized, this, &SpotlightOverlay::place);
    connect(view, &SpotlightView::finished, this, [this] { setOpen(false); });
    window->installEventFilter(this);
    hide();
}

bool SpotlightOverlay::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parent() && event->type() == QEvent::Resize) {
        setGeometry(parentWidget()->rect());
        place();
    }
    return false;
}

void SpotlightOverlay::place() {
    const QSize s = m_view->sizeHint().boundedTo(size() - QSize(40, 40));
    m_view->setGeometry((width() - s.width()) / 2, int(height() * 0.12), s.width(), s.height());
}

void SpotlightOverlay::setOpen(bool open, const QString &query) {
    m_open = open;
    if (open) {
        setGeometry(parentWidget()->rect());
        show();
        raise();
        m_view->open(query);
        place();
    } else {
        parentWidget()->setFocus();
    }
    m_fade.setTarget(open ? 1 : 0);
}

void SpotlightOverlay::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), Style::alpha(Style::get().ground(), 0.6 * qBound<qreal>(0, m_fade.value(), 1)));
}

void SpotlightOverlay::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_view->geometry().contains(event->position().toPoint()))
        setOpen(false);
}
