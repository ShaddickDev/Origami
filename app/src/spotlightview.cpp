#include "localchat.h"
#include "spotlightview.h"

#include <QFileInfo>
#include <algorithm>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "prismmark.h"
#include "rail.h"
#include "style.h"

// One size, whatever is found: the list scrolls inside it.
static const qreal kWidth = 760, kField = 62, kList = 372, kFooter = 44;
static const qreal kRow = 44, kHeader = 30, kCalc = 108, kActionRow = 34;
static const int kPage = 8;

static QString kindLabel(Hit::Kind k) {
    switch (k) {
    case Hit::App:
        return SpotlightView::tr("Application");
    case Hit::Page:
        return SpotlightView::tr("Origami");
    case Hit::Window:
        return SpotlightView::tr("Frame");
    case Hit::Theme:
        return SpotlightView::tr("Theme");
    case Hit::Command:
        return SpotlightView::tr("Command");
    case Hit::File:
        return SpotlightView::tr("File");
    case Hit::Calc:
        return SpotlightView::tr("Calculator");
    }
    return QString();
}

static QString sectionFor(int kind) {
    switch (kind) {
    case Hit::App:
        return SpotlightView::tr("Applications");
    case Hit::Window:
        return SpotlightView::tr("Frames");
    case Hit::Theme:
        return SpotlightView::tr("Themes");
    case Hit::Command:
        return SpotlightView::tr("Omarchy commands");
    case Hit::File:
        return SpotlightView::tr("Files");
    default:
        return SpotlightView::tr("Results");
    }
}

SpotlightView::SpotlightView(Search *search, OrigamiClient *client, Runner *runner, QWidget *parent)
    : Tactile(parent), m_search(search), m_client(client), m_runner(runner) {
    setMouseTracking(true);
    setAttribute(Qt::WA_TranslucentBackground);
    follow(&m_open);
    follow(&m_slide);
    follow(&m_rise);
    follow(&m_pop);
    m_mark = new PrismMark(this);
    m_field = new QLineEdit(this);
    m_chat = new LocalChat(this);
    m_chat->hide();
    connect(m_chat, &LocalChat::sent, this, [this] { m_field->setText("ai "); });
    connect(m_chat, &LocalChat::sendRequested, this, [this] { m_chat->submit(m_field->text().mid(3).trimmed()); });
    connect(m_chat, &LocalChat::installing, this, &SpotlightView::finished);
    m_field->setFrame(false);
    m_field->setAttribute(Qt::WA_MacShowFocusRect, false);
    m_field->installEventFilter(this);
    m_field->setPlaceholderText(tr("Search apps, frames, themes or type ai for local chat…"));
    m_field->setAccessibleName(tr("Search"));
    const auto restyle = [this] {
        const Style &st = Style::get();
        m_field->setFont(st.font(19));
        m_field->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; color: %1; selection-background-color: %2; }")
                                   .arg(st.ink().name(), st.accent().name()));
        QPalette pal = m_field->palette();
        pal.setColor(QPalette::PlaceholderText, st.inkFaint());
        m_field->setPalette(pal);
        update();
    };
    restyle();
    connect(&Style::get(), &Style::changed, this, restyle);
    connect(m_field, &QLineEdit::textChanged, this, [this] {
        m_rise.snap(0);
        m_rise.setTarget(1);
        placeField();
        refresh();
    });
    connect(search, &Search::filesFound, this, &SpotlightView::refresh);
    m_open.snap(1);
    m_rise.snap(1);
    refresh();
}

QSize SpotlightView::sizeHint() const { return QSize(int(kWidth), int(kField + kList + kFooter + 2)); }

QRectF SpotlightView::listRect() const { return QRectF(1, kField + 1, width() - 2, kList); }

QRectF SpotlightView::footerRect() const { return QRectF(1, height() - 1 - kFooter, width() - 2, kFooter); }

QRectF SpotlightView::filterRect() const {
    const int kind = m_search->kindOf(m_field->text());
    QString label = m_settingsOnly ? tr("Settings") : tr("All");
    for (const auto &p : m_search->prefixes())
        if (!m_settingsOnly && p.kind == kind)
            label = p.label;
    const qreal w = QFontMetricsF(Style::get().font(12, QFont::DemiBold)).horizontalAdvance(label) + 40;
    QRectF r(width() - 16 - w, (kField - 30) / 2 + 1, w, 30);
    if (isRightToLeft())
        r.moveLeft(16);
    return r;
}

void SpotlightView::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    placeField();
}

void SpotlightView::placeField() {
    m_chat->setGeometry(2, int(kField + 1), width() - 4, height() - int(kField) - 4);
    const QRectF filter = filterRect();
    const bool rtl = isRightToLeft();
    m_mark->setGeometry(rtl ? int(width() - 16 - 32) : 16, int((kField - 32) / 2 + 1), 32, 32);
    const int left = rtl ? int(filter.right() + 12) : 60;
    const int right = rtl ? int(width() - 60) : int(filter.left() - 12);
    m_field->setGeometry(left, int(10), right - left, int(kField - 18));
}

QStringList SpotlightView::sections() const {
    QStringList out;
    for (const Entry &e : m_entries)
        if (!e.section.isEmpty())
            out << e.section;
    return out;
}

void SpotlightView::open(const QString &query) {
    setActionsOpen(false);
    m_settingsOnly = bool(settingsSearch);
    if (m_settingsOnly) m_field->setPlaceholderText(tr("Search Origami settings…"));
    placeField();
    m_field->setText(query);
    m_field->setFocus();
    m_field->end(false);
    m_open.snap(0);
    m_open.setTarget(1);
    m_mark->flap();
    refresh();
    emit resized();
}

void SpotlightView::refresh() {
    const QString text = m_field->text();
    const bool chat = !m_settingsOnly && text.startsWith("ai ", Qt::CaseInsensitive) && m_search->kindOf(text) < 0;
    const bool entering = chat && m_chat->isHidden();
    m_chat->setVisible(chat);
    if (chat) {
        setActionsOpen(false);
        m_hits.clear();
        m_entries.clear();
        if (entering)
            m_chat->discover();
        update();
        return;
    }
    const int kind = m_search->kindOf(text);
    const QString typed = kind >= 0 ? text.mid(1).trimmed() : text.trimmed();
    QList<QPair<QString, QList<Hit>>> groups;
    if (m_settingsOnly) {
        const auto hits = settingsSearch(text.trimmed());
        if (!hits.isEmpty()) groups.append({tr("Settings"), hits});
    } else if (kind < 0 && typed.isEmpty()) {
        // Nothing typed: what's chosen most, then Origami's own pages.
        const QList<Hit> suggested = m_search->find(QString());
        QList<Hit> pages = Search::pages();
        pages.removeIf([&](const Hit &p) {
            return std::any_of(suggested.begin(), suggested.end(), [&](const Hit &h) { return h.key() == p.key(); });
        });
        if (!suggested.isEmpty())
            groups.append({tr("Suggestions"), suggested});
        groups.append({tr("Origami"), pages});
    } else {
        QList<Hit> found = m_search->find(text);
        if (!found.isEmpty() && found.first().kind == Hit::Calc)
            groups.append({tr("Calculator"), {found.takeFirst()}});
        if (!found.isEmpty())
            groups.append({sectionFor(kind), found});
    }
    m_hits.clear();
    m_entries.clear();
    for (const auto &g : groups) {
        m_entries.append({g.first, -1, 0, 0});
        for (const Hit &h : g.second) {
            m_entries.append({QString(), int(m_hits.size()), 0, 0});
            m_hits.append(h);
        }
    }
    layoutEntries();
    m_current = 0;
    m_scroll = 0;
    if (m_actionsOpen && m_hits.isEmpty())
        setActionsOpen(false);
    select(0);
    for (const Entry &e : m_entries)
        if (e.hit == 0)
            m_slide.snap(e.y);
    update();
}

void SpotlightView::layoutEntries() {
    qreal y = 4;
    for (Entry &e : m_entries) {
        e.y = y;
        e.h = !e.section.isEmpty() ? kHeader : m_hits[e.hit].kind == Hit::Calc ? kCalc : kRow;
        y += e.h;
    }
    m_contentH = y + 6;
}

QRectF SpotlightView::rowRect(int index) const {
    for (const Entry &e : m_entries)
        if (e.hit == index) {
            const QRectF list = listRect();
            const QRectF r(list.left() + 8, list.top() + e.y - m_scroll, list.width() - 16, e.h);
            if (r.bottom() <= list.top() || r.top() >= list.bottom())
                return {};
            return r;
        }
    return {};
}

void SpotlightView::select(int index) {
    if (m_hits.isEmpty())
        return;
    m_current = qBound(0, index, int(m_hits.size()) - 1);
    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry &e = m_entries[i];
        if (e.hit != m_current)
            continue;
        // Keep it in sight, with its section's title when it's the first.
        const qreal top = i > 0 && !m_entries[i - 1].section.isEmpty() ? m_entries[i - 1].y : e.y;
        if (top < m_scroll)
            m_scroll = top - 4;
        if (e.y + e.h > m_scroll + kList)
            m_scroll = e.y + e.h - kList + 6;
        m_scroll = qBound<qreal>(0, m_scroll, qMax<qreal>(0, m_contentH - kList));
        m_slide.setTarget(e.y);
    }
    m_action = 0;
    update();
}

void SpotlightView::stepKind(bool forward) {
    if (m_settingsOnly) {
        m_settingsOnly = false;
        m_field->setPlaceholderText(tr("Search apps, frames, themes or type ai for local chat…"));
        placeField();
        refresh();
        return;
    }
    // Through the kinds: everything, then each prefix's.
    const auto list = m_search->prefixes();
    const int kind = m_search->kindOf(m_field->text());
    int at = -1;
    for (int i = 0; i < list.size(); ++i)
        if (list[i].kind == kind)
            at = i;
    const int n = int(list.size()) + 1;
    const int next = ((at + 1) + (forward ? 1 : n - 1)) % n - 1;
    const QString rest = kind >= 0 ? m_field->text().mid(1).trimmed() : m_field->text();
    m_field->setText(next < 0 ? rest : list[next].symbol + rest);
}

void SpotlightView::runRow(int index) {
    if (index < 0 || index >= m_hits.size())
        return;
    const Hit hit = m_hits[index];
    if (!m_settingsOnly) m_search->chosen(hit);
    m_runner->run(hit, m_client);
    Burst::from(this, rowRect(index).center());
    emit finished();
}

void SpotlightView::setActionsOpen(bool open) {
    if (open && m_hits.isEmpty())
        open = false;
    m_actionsOpen = open;
    m_actionFilter.clear();
    m_action = 0;
    m_actionHover = -1;
    if (open) {
        m_pop.snap(0);
        m_pop.setTarget(1);
    }
    update();
}

QList<HitAction> SpotlightView::shownActions() const {
    if (m_hits.isEmpty())
        return {};
    QList<HitAction> out = m_search->actions(m_hits[m_current]);
    if (!m_actionFilter.isEmpty())
        out.removeIf([this](const HitAction &a) { return !a.label.contains(m_actionFilter, Qt::CaseInsensitive); });
    return out;
}

QRectF SpotlightView::actionRect(int index) const {
    const int n = int(shownActions().size());
    const qreal h = kActionRow + 10 + qMax(1, n) * kActionRow + 8;
    QRectF box(width() - 12 - 330, footerRect().top() - 8 - h, 330, h);
    if (isRightToLeft())
        box.moveLeft(12);
    if (index < 0)
        return box;
    return QRectF(box.left() + 6, box.top() + kActionRow + 10 + index * kActionRow, box.width() - 12, kActionRow);
}

void SpotlightView::runAction(int index) {
    const QList<HitAction> list = shownActions();
    if (index < 0 || index >= list.size())
        return;
    const HitAction a = list[index];
    const Hit hit = m_hits[m_current];
    if (a.id == "open") {
        setActionsOpen(false);
        runRow(m_current);
        return;
    }
    if (a.id == "forget") {
        // It leaves the suggestions; Spotlight stays open to show that.
        m_search->forget(hit);
        setActionsOpen(false);
        refresh();
        return;
    }
    setActionsOpen(false);
    m_runner->act(hit, a.id, m_client);
    emit finished();
}

bool SpotlightView::eventFilter(QObject *watched, QEvent *event) {
    if (watched != m_field)
        return false;
    auto *key = static_cast<QKeyEvent *>(event);
    const bool ctrl = event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride
                          ? bool(key->modifiers() & Qt::ControlModifier)
                          : false;
    // Ctrl + K, Ctrl + Enter and Escape are Spotlight's while it has the keys,
    // even where the window has a shortcut of its own on them.
    if (event->type() == QEvent::ShortcutOverride) {
        if (key->key() == Qt::Key_Escape
            || (ctrl && (key->key() == Qt::Key_K || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter))) {
            event->accept();
            return true;
        }
        return false;
    }
    if (event->type() != QEvent::KeyPress)
        return false;

    if (!m_chat->isHidden()) {
        if (key->key() == Qt::Key_Escape)
            m_field->clear();
        else if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            m_chat->submit(m_field->text().mid(3).trimmed());
        else
            return false;
        return true;
    }
    if (m_actionsOpen) {
        const int n = int(shownActions().size());
        switch (key->key()) {
        case Qt::Key_Down:
            m_action = n ? (m_action + 1) % n : 0;
            break;
        case Qt::Key_Up:
            m_action = n ? (m_action + n - 1) % n : 0;
            break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            runAction(m_action);
            return true;
        case Qt::Key_Escape:
            setActionsOpen(false);
            return true;
        case Qt::Key_Backspace:
            m_actionFilter.chop(1);
            m_action = 0;
            break;
        default:
            if (ctrl && key->key() == Qt::Key_K) {
                setActionsOpen(false);
                return true;
            }
            if (!ctrl && !key->text().isEmpty() && key->text().at(0).isPrint()) {
                m_actionFilter += key->text();
                m_action = 0;
            }
        }
        update();
        return true;
    }

    switch (key->key()) {
    case Qt::Key_Down:
        select(m_current + 1);
        return true;
    case Qt::Key_Up:
        select(m_current - 1);
        return true;
    case Qt::Key_PageDown:
        select(m_current + kPage);
        return true;
    case Qt::Key_PageUp:
        select(m_current - kPage);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (ctrl) {
            // The second action, or the first when there's only one.
            const QList<HitAction> list = shownActions();
            runAction(list.size() > 1 ? 1 : 0);
        } else {
            runRow(m_current);
        }
        return true;
    case Qt::Key_Escape:
        if (m_field->text().isEmpty())
            emit finished();
        else
            m_field->clear();
        return true;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        stepKind(key->key() == Qt::Key_Tab);
        return true;
    default:
        if (ctrl && key->key() == Qt::Key_K) {
            setActionsOpen(true);
            return true;
        }
        if (ctrl && key->key() >= Qt::Key_1 && key->key() <= Qt::Key_9) {
            runRow(key->key() - Qt::Key_1);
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

qreal SpotlightView::keysWidth(const QStringList &keys) {
    const QFontMetricsF fm(Style::get().font(11, QFont::DemiBold));
    qreal w = 0;
    for (const QString &k : keys)
        w += qMax<qreal>(22, fm.horizontalAdvance(k) + 12) + 4;
    return w - 4;
}

// Keyboard keys as little caps, the last ending at `right`.
void SpotlightView::paintKeys(QPainter &p, const QStringList &keys, qreal right, qreal centerY) {
    const Style &st = Style::get();
    p.setFont(st.font(11, QFont::DemiBold));
    const QFontMetricsF fm(p.font());
    qreal x = right - keysWidth(keys);
    for (const QString &k : keys) {
        const qreal w = qMax<qreal>(22, fm.horizontalAdvance(k) + 12);
        const QRectF cap(x, centerY - 11, w, 22);
        p.setPen(QPen(st.line(), 1));
        p.setBrush(Style::mix(st.paperHi(), st.ink(), 0.06));
        p.drawRoundedRect(cap, 5, 5);
        p.setPen(st.inkSoft());
        p.drawText(cap, Qt::AlignCenter, k);
        x += w + 4;
    }
}

static QRectF flipped(const QRectF &r, qreal width, bool rtl) {
    return rtl ? QRectF(width - r.right(), r.top(), r.width(), r.height()) : r;
}

void SpotlightView::paintRow(QPainter &p, const Hit &h, const QRectF &r, bool current) {
    const Style &st = Style::get();
    const bool rtl = isRightToLeft();
    const qreal W = width();
    // Icon, or a disc with the first letter, or the page's own glyph.
    const QRectF ic = flipped(QRectF(r.left() + 12, r.center().y() - 12, 24, 24), W, rtl);
    const QIcon icon = iconFor(h);
    if (h.kind == Hit::Page) {
        Rail::glyph(p, h.id, ic.adjusted(2, 2, -2, -2), st.accent());
    } else if (!icon.isNull()) {
        icon.paint(&p, ic.toRect());
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(Style::alpha(st.spectrum(int(qHash(h.title) % 6)), 0.85));
        p.drawRoundedRect(ic.adjusted(1, 1, -1, -1), 6, 6);
        p.setPen(st.ground());
        p.setFont(st.font(12, QFont::Bold));
        p.drawText(ic, Qt::AlignCenter, h.title.left(1).toUpper());
    }
    // What kind it is, quietly, at the end.
    p.setFont(st.font(12));
    const QString kind = kindLabel(h.kind);
    const qreal kindW = QFontMetricsF(p.font()).horizontalAdvance(kind) + 4;
    p.setPen(current ? st.inkSoft() : st.inkFaint());
    p.drawText(flipped(QRectF(r.right() - 14 - kindW, r.top(), kindW, r.height()), W, rtl), Qt::AlignVCenter | Qt::AlignRight, kind);
    // The title, then what it is, on one line.
    const qreal left = r.left() + 48, room = r.right() - 14 - kindW - 16 - left;
    p.setFont(st.font(14, current ? QFont::DemiBold : QFont::Normal));
    const QFontMetricsF tf(p.font());
    const QString title = tf.elidedText(h.title, Qt::ElideRight, room * (h.subtitle.isEmpty() ? 1 : 0.62));
    const qreal titleW = tf.horizontalAdvance(title) + 2;
    p.setPen(st.ink());
    p.drawText(flipped(QRectF(left, r.top(), titleW, r.height()), W, rtl), Qt::AlignVCenter | Qt::AlignLeft, title);
    if (!h.subtitle.isEmpty()) {
        p.setFont(st.font(13));
        const QFontMetricsF sf(p.font());
        const qreal subLeft = left + titleW + 10, subW = room - titleW - 10;
        p.setPen(st.inkFaint());
        p.drawText(flipped(QRectF(subLeft, r.top(), subW, r.height()), W, rtl), Qt::AlignVCenter | Qt::AlignLeft,
                   sf.elidedText(h.subtitle, Qt::ElideRight, subW));
    }
}

// A sum as a card: what was typed, and the answer, side by side.
void SpotlightView::paintCalc(QPainter &p, const Hit &h, const QRectF &r, bool current) {
    const Style &st = Style::get();
    const QRectF card = r.adjusted(0, 4, 0, -4);
    const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 6), 10);
    p.setPen(QPen(current ? st.accent() : st.line(), current ? 1.5 : 1));
    p.setBrush(Style::mix(st.paperHi(), st.ink(), 0.03));
    p.drawRoundedRect(card, rad, rad);
    const qreal half = (card.width() - 56) / 2;
    QRectF sum(card.left(), card.top(), half, card.height());
    QRectF answer(card.right() - half, card.top(), half, card.height());
    if (isRightToLeft())
        std::swap(sum, answer);
    p.setPen(st.ink());
    p.setFont(st.font(22));
    p.drawText(sum.adjusted(16, 0, -16, -22), Qt::AlignCenter, QFontMetricsF(p.font()).elidedText(h.id, Qt::ElideMiddle, half - 32));
    p.setFont(st.font(26, QFont::DemiBold));
    p.drawText(answer.adjusted(16, 0, -16, -22), Qt::AlignCenter,
               QFontMetricsF(p.font()).elidedText(h.title, Qt::ElideMiddle, half - 32));
    p.setPen(st.inkFaint());
    p.setFont(st.font(12));
    p.drawText(QRectF(sum.left(), card.bottom() - 32, sum.width(), 20), Qt::AlignCenter, tr("Sum"));
    p.drawText(QRectF(answer.left(), card.bottom() - 32, answer.width(), 20), Qt::AlignCenter, tr("Answer"));
    // The arrow between, pointing at the answer.
    p.setPen(st.inkSoft());
    p.setFont(st.font(20));
    p.drawText(QRectF(card.center().x() - 28, card.top(), 56, card.height() - 22), Qt::AlignCenter,
               isRightToLeft() ? QStringLiteral("←") : QStringLiteral("→"));
}

void SpotlightView::paintActions(QPainter &p) {
    const Style &st = Style::get();
    const qreal pop = qBound<qreal>(0, m_pop.value(), 1);
    const QRectF box = actionRect(-1);
    p.save();
    p.setOpacity(pop);
    p.translate(0, (1 - pop) * 8);
    const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 8), 12);
    st.shadow(p, box, rad, 1);
    p.setPen(QPen(st.line(), 1));
    p.setBrush(st.paperHi());
    p.drawRoundedRect(box, rad, rad);
    // What the actions are for, or what's typed to narrow them.
    const QRectF head(box.left() + 14, box.top() + 4, box.width() - 28, kActionRow);
    p.setFont(st.font(12, QFont::DemiBold));
    p.setPen(m_actionFilter.isEmpty() ? st.inkFaint() : st.ink());
    const QString what = m_actionFilter.isEmpty() ? m_hits[m_current].title : m_actionFilter;
    p.drawText(head, Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(p.font()).elidedText(what, Qt::ElideRight, head.width()));
    p.setPen(QPen(st.line(), 1));
    p.drawLine(QPointF(box.left() + 1, head.bottom() + 4), QPointF(box.right() - 1, head.bottom() + 4));
    const QList<HitAction> list = shownActions();
    if (list.isEmpty()) {
        p.setPen(st.inkFaint());
        p.setFont(st.font(13));
        p.drawText(actionRect(0), Qt::AlignCenter, tr("No actions match"));
    }
    for (int i = 0; i < list.size(); ++i) {
        const QRectF r = actionRect(i);
        if (i == m_action) {
            p.setPen(Qt::NoPen);
            p.setBrush(Style::mix(st.paperHi(), st.ink(), st.light() ? 0.07 : 0.1));
            p.drawRoundedRect(r, qMin<qreal>(rad, 7), qMin<qreal>(rad, 7));
        }
        p.setPen(list[i].id == "forget" ? st.inkSoft() : st.ink());
        p.setFont(st.font(13, i == m_action ? QFont::DemiBold : QFont::Normal));
        p.drawText(r.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, list[i].label);
        if (m_actionFilter.isEmpty() && i < 2) {
            const QStringList keys = i == 0 ? QStringList{QStringLiteral("↵")} : QStringList{tr("Ctrl"), QStringLiteral("↵")};
            const qreal w = keysWidth(keys);
            paintKeys(p, keys, isRightToLeft() ? r.left() + 10 + w : r.right() - 10, r.center().y());
        }
    }
    p.restore();
}

void SpotlightView::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal open = qBound<qreal>(0, m_open.value(), 1.2);
    const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 10), 16);
    // The panel unfolds downward from the search bar.
    const qreal full = height() - 2;
    const QRectF panel(1, 1, width() - 2, kField + (full - kField) * qMin<qreal>(open, 1));
    st.shadow(p, panel, rad, 0.9);
    p.setPen(QPen(st.line(), 1));
    p.setBrush(st.paperHi());
    p.drawRoundedRect(panel, rad, rad);
    p.setClipRect(panel);
    p.setPen(QPen(st.line(), 1));
    p.drawLine(QPointF(1, kField), QPointF(width() - 1, kField));

    if (!m_chat->isHidden()) {
        p.setPen(st.accent());
        p.setFont(st.font(12, QFont::DemiBold));
        p.drawText(filterRect(), Qt::AlignCenter, tr("AI"));
        return;
    }
    // The kind pill at the end of the search bar.
    {
        const QRectF f = filterRect();
        const int kind = m_search->kindOf(m_field->text());
        const bool hot = m_hover == -2;
        p.setPen(QPen(kind >= 0 ? st.accent() : hot ? st.inkSoft() : st.line(), 1));
        p.setBrush(kind >= 0 ? Style::alpha(st.accent(), 0.14) : hot ? st.paper() : Qt::transparent);
        p.drawRoundedRect(f, 8, 8);
        QString label = m_settingsOnly ? tr("Settings") : tr("All");
        for (const auto &pr : m_search->prefixes())
            if (!m_settingsOnly && pr.kind == kind)
                label = pr.label;
        p.setFont(st.font(12, QFont::DemiBold));
        p.setPen(kind >= 0 ? st.ink() : st.inkSoft());
        p.drawText(isRightToLeft() ? f.adjusted(24, 0, -12, 0) : f.adjusted(12, 0, -24, 0), Qt::AlignVCenter | Qt::AlignLeft, label);
        // Two small chevrons: Tab and Shift + Tab move through the kinds.
        const qreal cx = isRightToLeft() ? f.left() + 14 : f.right() - 14, cy = f.center().y();
        QPen pen(st.inkSoft(), 1.4);
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        p.drawPolyline(QPolygonF({{cx - 3.5, cy - 2}, {cx, cy - 5.5}, {cx + 3.5, cy - 2}}));
        p.drawPolyline(QPolygonF({{cx - 3.5, cy + 2}, {cx, cy + 5.5}, {cx + 3.5, cy + 2}}));
    }

    const QRectF list = listRect();
    p.save();
    p.setClipRect(list.intersected(panel));
    if (m_hits.isEmpty()) {
        const int kind = m_search->kindOf(m_field->text());
        p.setPen(st.inkFaint());
        p.setFont(st.font(14));
        p.drawText(list, Qt::AlignCenter, kind == Hit::File ? tr("Type to look through your files") : tr("Nothing found"));
    } else {
        // The current row: a sliding tab with an accent crease.
        const Entry *cur = nullptr;
        for (const Entry &e : m_entries)
            if (e.hit == m_current)
                cur = &e;
        if (cur && m_hits[m_current].kind != Hit::Calc) {
            const QRectF tab(list.left() + 8, list.top() + m_slide.value() - m_scroll, list.width() - 16, kRow);
            p.setPen(Qt::NoPen);
            p.setBrush(Style::mix(st.paperHi(), st.ink(), st.light() ? 0.06 : 0.09));
            p.drawRoundedRect(tab.adjusted(0, 1, 0, -1), qMin<qreal>(rad, 9), qMin<qreal>(rad, 9));
            p.setBrush(st.accent());
            const qreal cx = isRightToLeft() ? tab.right() - 3 : tab.left();
            p.drawRoundedRect(QRectF(cx, tab.top() + 12, 3, tab.height() - 24), 1.5, 1.5);
        }
        const qreal rise = qBound<qreal>(0, m_rise.value(), 1);
        int order = 0;
        for (const Entry &e : m_entries) {
            const qreal y = list.top() + e.y - m_scroll;
            if (y + e.h < list.top() || y > list.bottom())
                continue;
            const qreal shown = qBound<qreal>(0, rise * 1.6 - order++ * 0.06, 1);
            p.setOpacity(shown * qMin<qreal>(1, open));
            const QRectF r(list.left() + 8, y + (1 - shown) * 8, list.width() - 16, e.h);
            if (!e.section.isEmpty()) {
                p.setPen(st.inkFaint());
                p.setFont(st.font(11, QFont::DemiBold));
                p.drawText(r.adjusted(12, 8, -12, 0), Qt::AlignVCenter | Qt::AlignLeft, e.section);
            } else if (m_hits[e.hit].kind == Hit::Calc) {
                paintCalc(p, m_hits[e.hit], r, e.hit == m_current);
            } else {
                paintRow(p, m_hits[e.hit], r, e.hit == m_current);
            }
        }
        p.setOpacity(1);
    }
    p.restore();

    // The action bar: what Enter does, and where the rest are.
    const QRectF foot = footerRect();
    p.setOpacity(qMin<qreal>(1, open));
    p.setPen(QPen(st.line(), 1));
    p.setBrush(Style::mix(st.paperHi(), st.ink(), 0.025));
    QPainterPath footPath;
    footPath.addRoundedRect(foot.adjusted(0, 0, 0, 0), rad, rad);
    QPainterPath topHalf;
    topHalf.addRect(foot.adjusted(0, 0, 0, -rad));
    p.setPen(Qt::NoPen);
    p.drawPath(footPath.united(topHalf));
    p.setPen(QPen(st.line(), 1));
    p.drawLine(foot.topLeft(), foot.topRight());
    const bool rtl = isRightToLeft();
    p.setFont(st.font(12, QFont::DemiBold));
    p.setPen(st.inkFaint());
    p.drawText(flipped(QRectF(foot.left() + 16, foot.top(), 220, foot.height()), width(), rtl), Qt::AlignVCenter | Qt::AlignLeft,
               tr("Origami Spotlight"));
    if (!m_hits.isEmpty()) {
        const QStringList actionKeys{tr("Ctrl"), QStringLiteral("K")};
        const QStringList enterKeys{QStringLiteral("↵")};
        const QFontMetricsF fm(st.font(12, QFont::DemiBold));
        const QString primary = Search::primaryLabel(m_hits[m_current]);
        const QString actions = tr("Actions");
        // Laid out from the right: Actions + keys, a rule, primary + ↵.
        qreal x = foot.right() - 14;
        const qreal cy = foot.center().y();
        const qreal ak = keysWidth(actionKeys);
        const qreal aw = fm.horizontalAdvance(actions);
        const QRectF actionsButton(x - ak - 8 - aw - 8, foot.top() + 7, ak + 8 + aw + 16, foot.height() - 14);
        if (m_hover == -3 || m_actionsOpen) {
            p.setPen(Qt::NoPen);
            p.setBrush(Style::mix(st.paperHi(), st.ink(), 0.07));
            p.drawRoundedRect(flipped(actionsButton, width(), rtl), 6, 6);
        }
        const auto keysAt = [&](const QStringList &keys, qreal right) {
            paintKeys(p, keys, rtl ? width() - right + keysWidth(keys) : right, cy);
        };
        keysAt(actionKeys, x);
        x -= ak + 8;
        p.setFont(st.font(12, QFont::DemiBold));
        p.setPen(st.inkSoft());
        p.drawText(flipped(QRectF(x - aw, foot.top(), aw, foot.height()), width(), rtl), Qt::AlignVCenter | Qt::AlignRight, actions);
        x -= aw + 14;
        p.setPen(QPen(st.line(), 1));
        const qreal lx = rtl ? width() - x : x;
        p.drawLine(QPointF(lx, cy - 9), QPointF(lx, cy + 9));
        x -= 14;
        keysAt(enterKeys, x);
        x -= keysWidth(enterKeys) + 8;
        const qreal pw = fm.horizontalAdvance(primary);
        p.setFont(st.font(12, QFont::DemiBold));
        p.setPen(st.ink());
        p.drawText(flipped(QRectF(x - pw, foot.top(), pw, foot.height()), width(), rtl), Qt::AlignVCenter | Qt::AlignRight, primary);
    }
    p.setOpacity(1);
    if (m_actionsOpen)
        paintActions(p);
}

void SpotlightView::mouseMoveEvent(QMouseEvent *event) {
    const QPointF at = event->position();
    if (m_actionsOpen) {
        for (int i = 0; i < shownActions().size(); ++i)
            if (actionRect(i).contains(at) && i != m_action) {
                m_action = i;
                update();
            }
        return;
    }
    int hover = -1;
    for (int i = 0; i < m_hits.size(); ++i)
        if (rowRect(i).contains(at) && listRect().contains(at))
            hover = i;
    if (filterRect().contains(at))
        hover = -2;
    const QRectF foot = footerRect();
    if (!m_hits.isEmpty() && foot.contains(at) && (isRightToLeft() ? at.x() < 170 : at.x() > width() - 170))
        hover = -3;
    if (hover != m_hover) {
        m_hover = hover;
        if (hover >= 0)
            select(hover);
        setCursor(hover != -1 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void SpotlightView::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_chat->isHidden()) {
        if (filterRect().contains(event->position()))
            m_field->clear();
        return;
    }
    const QPointF at = event->position();
    if (m_actionsOpen) {
        for (int i = 0; i < shownActions().size(); ++i)
            if (actionRect(i).contains(at)) {
                runAction(i);
                return;
            }
        setActionsOpen(false);
        m_field->setFocus();
        return;
    }
    if (filterRect().contains(at)) {
        stepKind(true);
        m_field->setFocus();
        return;
    }
    const QRectF foot = footerRect();
    if (!m_hits.isEmpty() && foot.contains(at) && (isRightToLeft() ? at.x() < 170 : at.x() > width() - 170)) {
        setActionsOpen(true);
        m_field->setFocus();
        return;
    }
    for (int i = 0; i < m_hits.size(); ++i)
        if (rowRect(i).contains(at) && listRect().contains(at)) {
            runRow(i);
            return;
        }
}

void SpotlightView::wheelEvent(QWheelEvent *event) {
    if (m_actionsOpen)
        return;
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
