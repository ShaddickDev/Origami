#include "ownlayouts.h"

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "displaymanager.h"
#include "origamiclient.h"
#include "prismmark.h"
#include "style.h"
#include "wallpaperpage.h"

namespace {

// Names origamid accepts: letters, digits, spaces, - _ and dots, and not one
// of the built-in layouts.
bool plainName(const QString &s, bool emptyOk) {
    static const QRegularExpression plain(QStringLiteral("^[\\p{L}\\p{N} ._-]{0,40}$"));
    return (emptyOk || !s.trimmed().isEmpty()) && plain.match(s).hasMatch();
}

const QStringList builtIn = {"halves", "thirds", "wide-left", "wide-middle", "quarters", "side-stack"};

// The layout being made, drawn as the display with its zones.
class Preview : public QWidget {
public:
    QList<QRectF> zones;
    explicit Preview(QWidget *parent) : QWidget(parent) { setFixedSize(112, 70); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Style &st = Style::get();
        const QRectF screen = QRectF(rect()).adjusted(1, 1, -1, -1);
        p.setPen(QPen(st.line(), 1));
        p.setBrush(st.ground());
        p.drawRoundedRect(screen, 6, 6);
        const QRectF in = screen.adjusted(4, 4, -4, -4);
        p.setPen(Qt::NoPen);
        for (const QRectF &z : zones) {
            QRectF r(in.x() + z.left() * in.width(), in.y() + z.top() * in.height(), z.width() * in.width(),
                     z.height() * in.height());
            r = r.adjusted(1.5, 1.5, -1.5, -1.5);
            if (layoutDirection() == Qt::RightToLeft)
                r.moveLeft(in.left() + in.right() - r.right());
            p.setBrush(st.accent());
            p.setOpacity(0.55);
            p.drawRoundedRect(r, 3, 3);
        }
    }
};

} // namespace

QString OwnLayouts::file() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/origami/layouts.json";
}

QList<QRectF> OwnLayouts::zones(const QString &columns, int rows) {
    QList<double> widths;
    for (const QString &part : columns.split(QRegularExpression("[\\s,/]+"), Qt::SkipEmptyParts)) {
        bool ok = false;
        const double v = part.toDouble(&ok);
        if (!ok || v <= 0)
            return {};
        widths << v;
    }
    double total = 0;
    for (double w : widths)
        total += w;
    if (widths.isEmpty() || widths.size() > 6 || rows < 1 || rows > 3 || total <= 0)
        return {};
    QList<QRectF> out;
    double at = 0;
    for (int i = 0; i < widths.size(); ++i) {
        // Scaled to the whole width, so "2 1" is as good as "66 33".
        const double l = at, r = i == widths.size() - 1 ? 1.0 : at + widths[i] / total;
        at = r;
        const int n = i == widths.size() - 1 ? rows : 1;
        for (int k = 0; k < n; ++k)
            out << QRectF(QPointF(l, double(k) / n), QPointF(r, double(k + 1) / n));
    }
    for (const QRectF &z : out)
        if (z.width() < 0.05 || z.height() < 0.05)
            return {};
    return out.size() <= 8 ? out : QList<QRectF>{};
}

QList<OwnLayouts::Layout> OwnLayouts::load() {
    QFile f(file());
    QList<Layout> out;
    if (!f.open(QIODevice::ReadOnly))
        return out;
    for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        Layout l{o["name"].toString(), o["display"].toString(), {}};
        for (const QJsonValue &z : o["zones"].toArray()) {
            const QJsonArray a = z.toArray();
            l.zones << QRectF(QPointF(a.at(0).toDouble(), a.at(1).toDouble()),
                              QPointF(a.at(2).toDouble(), a.at(3).toDouble()));
        }
        if (plainName(l.name, false) && !l.zones.isEmpty())
            out << l;
    }
    return out;
}

OwnLayouts::OwnLayouts(OrigamiClient *client, QWidget *parent) : Card(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(18, 14, 18, 14);
    col->setSpacing(8);
    col->addWidget(new Ink(tr("Your snap layouts"), 14, QFont::DemiBold));
    m_empty = new Ink(tr("None yet. Make one below: it shows up in the snap layouts beside the built-in ones."), 13,
                      QFont::Normal, Ink::Soft);
    m_empty->setWordWrap(true);
    col->addWidget(m_empty);
    m_list = new QVBoxLayout;
    m_list->setSpacing(4);
    col->addLayout(m_list);

    auto *making = new QHBoxLayout;
    making->setSpacing(10);
    making->setContentsMargins(0, 6, 0, 0);
    m_preview = new Preview(this);
    making->addWidget(m_preview, 0, Qt::AlignTop);
    auto *fields = new QGridLayout;
    fields->setSpacing(8);
    m_name = paperField(tr("Name"), this);
    m_name->setMaxLength(40);
    m_columns = paperField(tr("Columns in %, such as 60 40"), this);
    m_columns->setText(QStringLiteral("60 40"));
    m_rows = new PaperDropdown(this);
    m_rows->setAccessibleName(tr("Rows in the last column"));
    m_rows->setItems({{"1", tr("Last column whole"), QString()},
                      {"2", tr("Last column in two"), QString()},
                      {"3", tr("Last column in three"), QString()}});
    m_rows->setCurrent("1");
    m_display = new PaperDropdown(this);
    m_display->setAccessibleName(tr("Display"));
    m_add = new PaperButton(tr("Add"), true, this);
    fields->addWidget(m_name, 0, 0);
    fields->addWidget(m_columns, 0, 1);
    fields->addWidget(m_rows, 1, 0);
    fields->addWidget(m_display, 1, 1);
    making->addLayout(fields, 1);
    making->addWidget(m_add, 0, Qt::AlignBottom);
    col->addLayout(making);

    connect(m_columns, &QLineEdit::textChanged, this, &OwnLayouts::refreshPreview);
    connect(m_rows, &PaperDropdown::picked, this, &OwnLayouts::refreshPreview);
    connect(m_add, &PaperButton::clicked, this, [this] { add(); });
    connect(m_name, &QLineEdit::returnPressed, this, [this] { add(); });
    connect(client, &OrigamiClient::stateChanged, this, &OwnLayouts::refreshDisplays);
    connect(client, &OrigamiClient::displaysChanged, this, &OwnLayouts::refreshDisplays);

    m_layouts = load();
    refresh();
    refreshDisplays();
    refreshPreview();
}

void OwnLayouts::refreshPreview() {
    static_cast<Preview *>(m_preview)->zones = zones(m_columns->text(), m_rows->current().toInt());
    m_preview->update();
}

void OwnLayouts::refreshDisplays() {
    QList<PaperDropdown::Item> items{{QString(), tr("Every display"), QString()}};
    for (const auto &d : m_client->displays())
        items.append({d.name, d.name, d.model});
    const QString was = m_display->current();
    m_display->setItems(items);
    m_display->setCurrent(was);
}

bool OwnLayouts::add() {
    const QString name = m_name->text().trimmed();
    const QList<QRectF> z = zones(m_columns->text(), m_rows->current().toInt());
    if (!plainName(name, false) || builtIn.contains(name)) {
        emit said(tr("Give the layout a short name of letters and digits, not one of the built-in ones."), true);
        return false;
    }
    if (z.isEmpty()) {
        emit said(tr("Columns are percentages with spaces between, such as 50 25 25."), true);
        return false;
    }
    if (m_layouts.size() >= 24) {
        emit said(tr("That's as many layouts as there's room for: remove one first."), true);
        return false;
    }
    for (const Layout &l : std::as_const(m_layouts))
        if (l.name == name) {
            emit said(tr("There's a layout called %1 already.").arg(name), true);
            return false;
        }
    m_layouts << Layout{name, m_display->current(), z};
    save();
    m_name->clear();
    refresh();
    return true;
}

void OwnLayouts::remove(const QString &name) {
    for (int i = 0; i < m_layouts.size(); ++i)
        if (m_layouts[i].name == name) {
            m_layouts.removeAt(i);
            break;
        }
    save();
    refresh();
}

void OwnLayouts::save() {
    QJsonArray all;
    for (const Layout &l : std::as_const(m_layouts)) {
        QJsonArray zs;
        for (const QRectF &z : l.zones)
            zs.append(QJsonArray{z.left(), z.top(), z.right(), z.bottom()});
        all.append(QJsonObject{{"name", l.name}, {"display", l.display}, {"zones", zs}});
    }
    QDir().mkpath(QFileInfo(file()).absolutePath());
    QSaveFile f(file());
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(all).toJson()) < 0 || !f.commit())
        emit said(tr("Couldn't save your snap layouts."), true);
}

PaperButton *OwnLayouts::removeButton(const QString &name) const {
    for (const auto &r : m_rowButtons)
        if (r.first == name)
            return r.second;
    return nullptr;
}

void OwnLayouts::refresh() {
    // Later, not now: this runs inside a Remove button's own click.
    const auto drop = [](QWidget *w) {
        if (w) {
            w->hide();
            w->deleteLater();
        }
    };
    while (QLayoutItem *item = m_list->takeAt(0)) {
        if (QLayout *l = item->layout())
            while (QLayoutItem *inner = l->takeAt(0)) {
                drop(inner->widget());
                delete inner;
            }
        drop(item->widget());
        delete item;
    }
    m_rowButtons.clear();
    for (const Layout &l : std::as_const(m_layouts)) {
        auto *row = new QHBoxLayout;
        auto *pic = new Preview(this);
        pic->setFixedSize(48, 30);
        pic->zones = l.zones;
        row->addWidget(pic);
        row->addWidget(new Ink(l.name, 13), 1);
        row->addWidget(new Ink(l.display.isEmpty() ? tr("Every display") : l.display, 12, QFont::Normal, Ink::Soft));
        auto *remove = new PaperButton(tr("Remove"), false, this);
        remove->setAccessibleName(tr("Remove %1").arg(l.name));
        row->addWidget(remove);
        const QString name = l.name;
        connect(remove, &PaperButton::clicked, this, [this, name] { this->remove(name); });
        m_list->addLayout(row);
        m_rowButtons << qMakePair(name, remove);
    }
    m_empty->setVisible(m_rowButtons.isEmpty());
}
