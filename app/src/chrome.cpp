#include "chrome.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QVBoxLayout>

#include "dial.h"
#include "foldswitch.h"
#include "style.h"

Ink::Ink(const QString &text, qreal size, int weight, Tone tone, QWidget *parent)
    : QLabel(text, parent), m_size(size), m_weight(weight), m_tone(tone) {
    setWordWrap(true);
    restyle();
    connect(&Style::get(), &Style::changed, this, &Ink::restyle);
}

void Ink::restyle() {
    const Style &st = Style::get();
    setFont(st.font(m_size, m_weight));
    QPalette pal = palette();
    pal.setColor(QPalette::WindowText, m_tone == Strong ? st.ink() : m_tone == Soft ? st.inkSoft() : st.inkFaint());
    setPalette(pal);
}

void Ink::changeEvent(QEvent *event) {
    // The app palette changes with the theme; keep this label's own tone.
    if (event->type() == QEvent::PaletteChange && palette().color(QPalette::WindowText) != Style::get().ink()
        && m_tone == Strong)
        restyle();
    QLabel::changeEvent(event);
}

Card::Card(QWidget *parent) : QWidget(parent) { setAttribute(Qt::WA_StyledBackground, false); }

void Card::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(4, 3, -4, -6);
    const qreal rad = st.radius();
    st.shadow(p, r, rad, st.glassActive() ? 0.16 : 0.12);
    p.setPen(Qt::NoPen);
    p.setBrush(st.cardSurface());
    p.drawRoundedRect(r, rad, rad);
    if (st.glassActive() && st.glassStyle() == "liquid") {
        const qreal shine = qBound<qreal>(0.0, st.glassHighlights() / 100.0, 1.0);
        // Subtle live liquid top sheen and crisp opposing rim catchlight.
        QPainterPath clip;
        clip.addRoundedRect(r, rad, rad);
        p.save();
        p.setClipPath(clip);
        QLinearGradient sheen(r.topLeft(), QPointF(r.left(), r.top() + qMin<qreal>(r.height() * 0.55, 64.0)));
        sheen.setColorAt(0.0, QColor(255, 255, 255, int((st.light() ? 38 : 18) * (0.35 + 0.65 * shine))));
        sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(r, sheen);
        p.restore();
        QLinearGradient rim(r.topLeft(), r.bottomRight());
        rim.setColorAt(0.0, QColor(255, 255, 255, int((st.light() ? 150 : 95) * (0.30 + 0.70 * shine))));
        rim.setColorAt(0.45, st.cardBorder());
        rim.setColorAt(1.0, QColor(255, 255, 255, int((st.light() ? 90 : 52) * (0.30 + 0.70 * shine))));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QBrush(rim), 1.0));
        p.drawRoundedRect(r, rad, rad);
    } else {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(st.cardBorder(), 1.0));
        p.drawRoundedRect(r, rad, rad);
    }
}

FoldRow::FoldRow(const QString &title, const QString &detail, QWidget *parent) : Card(parent) {
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(20, 12, 16, 14);
    row->setSpacing(14);
    auto *words = new QVBoxLayout;
    words->setSpacing(2);
    words->addWidget(new Ink(title, 14, QFont::DemiBold));
    if (!detail.isEmpty())
        words->addWidget(new Ink(detail, 12, QFont::Normal, Ink::Soft));
    row->addLayout(words, 1);
    m_fold = new FoldSwitch(this);
    m_fold->setAccessibleName(title);
    row->addWidget(m_fold, 0, Qt::AlignVCenter);
    setCursor(Qt::PointingHandCursor);
}

void FoldRow::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        m_fold->flip();
}

DialCard::DialCard(const QString &title, QWidget *parent) : QWidget(parent) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(2, 4, 2, 4);
    col->setSpacing(4);
    auto *top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(8);
    top->addWidget(new Ink(title, 13, QFont::DemiBold));
    top->addStretch();
    m_reading = new Ink({}, 13, QFont::DemiBold, Ink::Soft);
    top->addWidget(m_reading);
    col->addLayout(top);
    m_dial = new Dial(this);
    m_dial->setAccessibleName(title);
    col->addWidget(m_dial);
    const auto syncText = [this] {
        m_reading->setText(QLocale().toString(m_dial->value()) + m_dial->unit());
    };
    syncText();
    connect(m_dial, &Dial::displayChanged, this, syncText);
    connect(m_dial, &Dial::valueChanged, this, syncText);
}

// The old page, fading cleanly out over the new one.
class FadeTransition : public QWidget {
public:
    FadeTransition(QWidget *parent, const QPixmap *old, Spring *t) : QWidget(parent), m_old(old), m_t(t) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const qreal t = qBound<qreal>(0.0, m_t->value(), 1.0);
        // Clean, restrained crossfade with no 3D rotation or bounce.
        const qreal ease = 1.0 - (1.0 - t) * (1.0 - t);
        p.setOpacity(1.0 - ease);
        p.drawPixmap(QPointF(0, 0), *m_old);
    }

private:
    const QPixmap *m_old;
    Spring *m_t;
};

PageStack::PageStack(QWidget *parent) : QWidget(parent) {
    m_t.setParams(460, 44);
    m_overlay = new FadeTransition(this, &m_old, &m_t);
    m_overlay->hide();
    connect(&m_t, &Spring::changed, m_overlay, qOverload<>(&QWidget::update));
    connect(&m_t, &Spring::settled, this, [this] {
        if (m_t.value() >= 1) {
            m_overlay->hide();
            m_old = QPixmap();
        }
    });
}

void PageStack::addPage(QWidget *page) {
    page->setParent(this);
    page->setGeometry(rect());
    page->setVisible(m_pages.isEmpty());
    page->installEventFilter(this);
    m_pages.append(page);
    if (m_current < 0)
        m_current = 0;
    m_overlay->raise();
}

void PageStack::clear() {
    for (QWidget *w : m_pages)
        w->deleteLater();
    m_pages.clear();
    m_current = -1;
    m_overlay->hide();
}

bool PageStack::eventFilter(QObject *, QEvent *) { return false; }

void PageStack::setCurrent(int index) {
    if (index < 0 || index >= m_pages.size() || index == m_current)
        return;
    QWidget *old = m_pages.value(m_current);
    const bool animate = isVisible() && old && Style::get().motion() != Motion::Off;
    if (animate)
        m_old = old->grab();
    if (old)
        old->hide();
    m_current = index;
    m_pages[index]->setGeometry(rect());
    m_pages[index]->show();
    if (animate) {
        m_overlay->setGeometry(rect());
        m_overlay->raise();
        m_overlay->show();
        m_t.snap(0);
        m_t.setTarget(1);
    }
}

void PageStack::resizeEvent(QResizeEvent *event) {
    for (QWidget *w : m_pages)
        w->setGeometry(QRect(QPoint(), event->size()));
    m_overlay->setGeometry(QRect(QPoint(), event->size()));
}

Toast::Toast(QWidget *window) : QWidget(window) {
    setObjectName("toast");
    connect(&m_shown, &Spring::changed, this, [this] {
        place();
        update();
    });
    connect(&m_shown, &Spring::settled, this, [this] {
        if (m_shown.value() <= 0)
            hide();
    });
    m_hide.setSingleShot(true);
    m_hide.setInterval(4200);
    connect(&m_hide, &QTimer::timeout, this, [this] { m_shown.setTarget(0); });
    window->installEventFilter(this);
    hide();
}

bool Toast::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parent() && event->type() == QEvent::Resize)
        place();
    return false;
}

void Toast::say(const QString &text, std::function<void()> undo, bool warning) {
    const bool undoable = bool(undo);
    m_text = text;
    m_undo = std::move(undo);
    m_undoable = undoable;
    m_warning = warning;
    const QFontMetrics fm(Style::get().font(13, QFont::DemiBold));
    const int undoW = undoable ? fm.horizontalAdvance(tr("Undo")) + 36 : 0;
    resize(qMin(parentWidget()->width() - 40, fm.horizontalAdvance(text) + 44 + undoW), 44);
    show();
    raise();
    m_shown.setTarget(1);
    place();
    update();
    if (warning)
        m_hide.stop();
    else
        m_hide.start();
}

void Toast::place() {
    const QWidget *w = parentWidget();
    const qreal t = m_shown.value();
    move((w->width() - width()) / 2, int(w->height() - (height() + 22) * t + (1 - t) * 10));
}

QRectF Toast::undoRect() const {
    if (!m_undoable)
        return {};
    const QFontMetrics fm(Style::get().font(13, QFont::DemiBold));
    const int w = fm.horizontalAdvance(tr("Undo")) + 24;
    return QRectF(width() - w - 8, 7, w, height() - 14);
}

void Toast::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(qBound<qreal>(0, m_shown.value(), 1));
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    const qreal rad = qMin<qreal>(r.height() / 2, qMax<qreal>(st.radius(), 4));
    p.setPen(QPen(m_warning ? st.danger() : st.line(), 1));
    p.setBrush(st.paperHi());
    p.drawRoundedRect(r, rad, rad);
    p.setPen(st.ink());
    p.setFont(st.font(13, QFont::DemiBold));
    const QRectF u = undoRect();
    p.drawText(r.adjusted(18, 0, -(u.isNull() ? 18 : u.width() + 18), 0), Qt::AlignVCenter | Qt::AlignLeft,
               QFontMetrics(p.font()).elidedText(m_text, Qt::ElideRight, int(r.width() - 36 - u.width())));
    if (!u.isNull()) {
        p.setPen(Qt::NoPen);
        p.setBrush(st.accent());
        p.drawRoundedRect(u, qMin<qreal>(u.height() / 2, rad), qMin<qreal>(u.height() / 2, rad));
        p.setPen(st.onAccent());
        p.drawText(u, Qt::AlignCenter, tr("Undo"));
    }
}

void Toast::mouseReleaseEvent(QMouseEvent *event) {
    m_shown.setTarget(0);
    if (!undoRect().contains(event->position()))
        return;
    // Once: a second press would undo the undo.
    const auto undo = std::move(m_undo);
    m_undo = nullptr;
    m_undoable = false;
    if (undo)
        undo();
}

void Toast::enterEvent(QEnterEvent *) { m_hide.stop(); }
void Toast::leaveEvent(QEvent *) {
    if (!m_warning && m_shown.target() > 0.5)
        m_hide.start();
}

HelpOverlay::HelpOverlay(QWidget *window) : QWidget(window) {
    setObjectName("help");
    connect(&m_fade, &Spring::changed, this, qOverload<>(&QWidget::update));
    connect(&m_fade, &Spring::settled, this, [this] {
        if (!m_open)
            hide();
    });
    window->installEventFilter(this);
    hide();
}

bool HelpOverlay::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parent() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return false;
}

void HelpOverlay::setOpen(bool open) {
    m_open = open;
    if (open) {
        setGeometry(parentWidget()->rect());
        show();
        raise();
    }
    m_fade.setTarget(open ? 1 : 0);
}

void HelpOverlay::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal t = qBound<qreal>(0, m_fade.value(), 1);
    p.fillRect(rect(), Style::alpha(st.ground(), 0.72 * t));
    const QList<QPair<QString, QString>> keys = {
        {tr("1 – 9"), tr("Go to the first nine pages")},
        {tr("Ctrl + F"), tr("Search settings")},
        {tr("Alt + Left / Right"), tr("Back or forward")},
        {tr("Ctrl + Page Up / Down"), tr("Previous or next page")},
        {tr("Tab"), tr("Move between controls")},
        {tr("Space or Enter"), tr("Toggle a switch, press a button")},
        {tr("Arrow keys"), tr("Adjust a slider, pick a card, move the bar")},
        {tr("Page Up / Down"), tr("Move a slider a long way")},
        {tr("Ctrl + Z"), tr("Undo")},
        {tr("Ctrl + Shift + Z"), tr("Redo")},
        {tr("Ctrl + K or /"), tr("Search settings in Spotlight (Tab for all results)")},
        {tr("?"), tr("Show or hide this")},
        {tr("Q"), tr("Quit")},
    };
    const qreal rowH = 30;
    const QSizeF size(qMin(560, width() - 60), 80 + keys.size() * rowH);
    QRectF panel(QPointF(), size);
    panel.moveCenter(QPointF(width() / 2.0, height() / 2.0 + (1 - t) * 18));
    p.setOpacity(t);
    st.shadow(p, panel, st.radius(), 0.9);
    p.setPen(QPen(st.line(), 1));
    p.setBrush(st.paperHi());
    p.drawRoundedRect(panel, st.radius(), st.radius());
    p.setPen(st.ink());
    p.setFont(st.font(18, QFont::DemiBold));
    p.drawText(panel.adjusted(28, 20, -28, 0), Qt::AlignTop | Qt::AlignLeft, tr("Shortcuts"));
    for (int i = 0; i < keys.size(); ++i) {
        const QRectF row(panel.left() + 28, panel.top() + 62 + i * rowH, panel.width() - 56, rowH);
        p.setFont(st.font(13, QFont::DemiBold));
        p.setPen(st.accent());
        p.drawText(row, Qt::AlignVCenter | Qt::AlignLeft, keys[i].first);
        p.setFont(st.font(13));
        p.setPen(st.inkSoft());
        p.drawText(row.adjusted(row.width() * 0.42, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, keys[i].second);
    }
}
