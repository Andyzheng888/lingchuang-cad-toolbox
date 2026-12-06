/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "lc_lingchuangworkbench.h"

#include <QAction>
#include <QDockWidget>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMdiArea>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSizePolicy>
#include <QStringList>
#include <QSystemTrayIcon>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "lc_graphicviewport.h"
#include "lc_selectedset.h"
#include "qc_applicationwindow.h"
#include "rs_document.h"
#include "rs_graphic.h"
#include "rs_graphicview.h"
#include "rs_hatch.h"
#include "rs_layer.h"
#include "rs_mtext.h"
#include "rs_settings.h"
#include "rs_text.h"
#include "rs_units.h"

namespace {
struct Command {
    const char* action;
    const char* label;
};

struct SelectionTotals {
    int entities = 0;
    int blocks = 0;
    double length = 0.0;
    double hatchArea = 0.0;
};

QMap<QString, SelectionTotals> selectionSummary(const QC_ApplicationWindow& window) {
    QMap<QString, SelectionTotals> rows;
    const auto* document = window.getCurrentDocument();
    if (!document) {
        return rows;
    }

    for (const auto* entity : *document->getSelection()) {
        if (entity->isDeleted() || !entity->isVisible()) {
            continue;
        }
        const auto* layer = entity->getLayer();
        auto& row = rows[layer ? layer->getName() : QStringLiteral("0")];
        ++row.entities;
        switch (entity->rtti()) {
        case RS2::EntityInsert:
            ++row.blocks;
            break;
        case RS2::EntityHatch: {
            const double area = static_cast<const RS_Hatch*>(entity)->getTotalArea();
            if (std::isfinite(area) && area > 0) {
                row.hatchArea += area;
            }
            break;
        }
        case RS2::EntityLine:
        case RS2::EntityArc:
        case RS2::EntityCircle:
        case RS2::EntityEllipse:
        case RS2::EntityPolyline:
        case RS2::EntitySpline: {
            const double length = entity->getLength();
            if (std::isfinite(length) && length > 0) {
                row.length += length;
            }
            break;
        }
        default:
            break;
        }
    }
    return rows;
}

QString currentUnit(const QC_ApplicationWindow& window) {
    const auto* view = window.getCurrentGraphicView();
    const auto* graphic = view ? view->getGraphic(true) : nullptr;
    if (!graphic || graphic->getUnit() == RS2::None) {
        return QStringLiteral("图纸单位");
    }
    switch (graphic->getUnit()) {
    case RS2::Inch: return QStringLiteral("in");
    case RS2::Foot: return QStringLiteral("ft");
    default: return RS_Units::unitToSign(graphic->getUnit());
    }
}

QString csvField(QString text) {
    const auto trimmed = text.trimmed();
    if (!trimmed.isEmpty() && QStringLiteral("=+-@").contains(trimmed.front())) {
        text.prepend(QLatin1Char('\''));
    }
    text.replace(QStringLiteral("\""), QStringLiteral("\"\""));
    return QStringLiteral("\"%1\"").arg(text);
}

void addAction(QC_ApplicationWindow& window, QWidget& target, const Command& command) {
    auto* source = window.getAction(QString::fromLatin1(command.action));
    Q_ASSERT(source);
    if (!source) {
        return;
    }
    auto* item = new QAction(source->icon(), QString::fromUtf8(command.label), &target);
    item->setEnabled(source->isEnabled());
    QObject::connect(source, &QAction::changed, item, [source, item]() {
        item->setEnabled(source->isEnabled());
        item->setIcon(source->icon());
    });
    QObject::connect(item, &QAction::triggered, source, &QAction::trigger);
    target.addAction(item);
}

QMenu* addMenu(QToolBar& bar, QC_ApplicationWindow& window, const QString& label,
               std::initializer_list<Command> commands) {
    auto* button = new QToolButton(&bar);
    button->setText(label);
    button->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(button);
    button->setMenu(menu);
    for (const auto& command : commands) {
        addAction(window, *menu, command);
    }
    bar.addWidget(button);
    return menu;
}

void findDrawingText(QC_ApplicationWindow& window) {
    if (!window.getCurrentDocument()) {
        QMessageBox::information(&window, QStringLiteral("查找文字"), QStringLiteral("请先打开图纸。"));
        return;
    }

    bool ok = false;
    const auto query = QInputDialog::getText(&window, QStringLiteral("查找文字"),
                                             QStringLiteral("当前图纸的可见文字"),
                                             QLineEdit::Normal, {}, &ok).trimmed();
    auto* document = window.getCurrentDocument();
    if (!ok || query.isEmpty() || !document) {
        return;
    }

    QList<RS_Entity*> entities;
    QStringList labels;
    for (auto* entity : *document) {
        if (entity->isDeleted() || !entity->isVisible()) {
            continue;
        }
        QString text;
        if (entity->rtti() == RS2::EntityText) {
            text = static_cast<const RS_Text*>(entity)->getText();
        } else if (entity->rtti() == RS2::EntityMText) {
            text = static_cast<const RS_MText*>(entity)->getText();
        }
        if (text.contains(query, Qt::CaseInsensitive)) {
            entities << entity;
            const auto* layer = entity->getLayer();
            labels << QStringLiteral("%1  [%2]  %3").arg(entities.size())
                          .arg(layer ? layer->getName() : QStringLiteral("0"))
                          .arg(text.simplified().left(160));
        }
    }
    if (entities.isEmpty()) {
        QMessageBox::information(&window, QStringLiteral("查找文字"), QStringLiteral("当前图纸没有匹配的可见文字。"));
        return;
    }

    const auto chosen = QInputDialog::getItem(&window, QStringLiteral("查找结果"),
                                              QStringLiteral("选择一条结果定位到图纸"),
                                              labels, 0, false, &ok);
    auto* view = window.getCurrentGraphicView();
    if (!ok || window.getCurrentDocument() != document || !view) {
        return;
    }
    const auto index = labels.indexOf(chosen);
    if (index < 0) {
        return;
    }

    QList<RS_Entity*> previous;
    document->collectSelected(previous);
    document->select(previous, false);
    auto* entity = entities.at(index);
    document->select(QList<RS_Entity*>{entity});
    const auto low = entity->getMin();
    const auto high = entity->getMax();
    const double padding = std::max({high.x - low.x, high.y - low.y, 1e-6});
    view->getViewPort()->zoomWindow(low - RS_Vector(padding, padding), high + RS_Vector(padding, padding));
    view->redraw();
}

QDockWidget* addMeasurementDock(QC_ApplicationWindow& window) {
    auto* dock = new QDockWidget(QStringLiteral("测量统计"), &window);
    dock->setObjectName(QStringLiteral("LingChuangMeasurementDock"));
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* panel = new QWidget(dock);
    auto* layout = new QVBoxLayout(panel);
    auto* report = new QLabel(panel);
    report->setWordWrap(true);
    report->setTextFormat(Qt::PlainText);
    auto* refresh = new QPushButton(QStringLiteral("统计当前选区"), panel);
    auto* exportCsv = new QPushButton(QStringLiteral("导出选区表格"), panel);
    layout->addWidget(report);
    layout->addWidget(refresh);
    layout->addWidget(exportCsv);
    layout->addStretch();

    const auto updateSummary = [&window, report, exportCsv]() {
        const auto rows = selectionSummary(window);
        if (rows.empty()) {
            report->setText(QStringLiteral("先在图纸中选择要统计的对象。"));
            exportCsv->setEnabled(false);
            return;
        }

        SelectionTotals total;
        for (const auto& row : rows) {
            total.entities += row.entities;
            total.blocks += row.blocks;
            total.length += row.length;
            total.hatchArea += row.hatchArea;
        }
        report->setText(QStringLiteral("选中对象  %1\n图块  %2\n线弧累计  %3 %4\n填充净面积合计  %5 %4²\n图层  %6")
                            .arg(total.entities)
                            .arg(total.blocks)
                            .arg(total.length, 0, 'f', 3)
                            .arg(currentUnit(window))
                            .arg(total.hatchArea, 0, 'f', 3)
                            .arg(rows.size()));
        exportCsv->setEnabled(true);
    };
    QObject::connect(refresh, &QPushButton::clicked, panel, updateSummary);
    if (auto* mdi = window.findChild<QMdiArea*>()) {
        QObject::connect(mdi, &QMdiArea::subWindowActivated, panel, updateSummary);
    }
    QObject::connect(exportCsv, &QPushButton::clicked, panel, [&window, updateSummary]() {
        const auto rows = selectionSummary(window);
        if (rows.empty()) {
            updateSummary();
            return;
        }
        const auto unit = currentUnit(window);
        const auto path = QFileDialog::getSaveFileName(&window, QStringLiteral("导出选区表格"),
                                                      QStringLiteral("选区统计.csv"),
                                                      QStringLiteral("CSV 文件 (*.csv)"));
        if (path.isEmpty()) {
            return;
        }

        QByteArray data("\xef\xbb\xbf");
        data.append(QStringLiteral("图层,对象数,图块数,线弧累计,长度单位,填充净面积合计,面积单位\r\n").toUtf8());
        for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
            const auto& row = it.value();
            data.append(QStringLiteral("%1,%2,%3,%4,%5,%6,%7\r\n")
                            .arg(csvField(it.key()))
                            .arg(row.entities)
                            .arg(row.blocks)
                            .arg(row.length, 0, 'g', 15)
                            .arg(csvField(unit))
                            .arg(row.hatchArea, 0, 'g', 15)
                            .arg(csvField(unit + QStringLiteral("²")))
                            .toUtf8());
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            QMessageBox::warning(&window, QStringLiteral("导出失败"), file.errorString());
        }
    });

    dock->setWidget(panel);
    window.addDockWidget(Qt::RightDockWidgetArea, dock);
    updateSummary();
    return dock;
}
}

void installLingChuangWorkbench(QC_ApplicationWindow& window) {
    auto* summary = addMeasurementDock(window);
    if (auto* properties = window.findChild<QDockWidget*>(QStringLiteral("property_sheet"))) {
        window.tabifyDockWidget(properties, summary);
        summary->raise();
    }
    if (LC_GET_ONE_BOOL("Startup", "FirstLoad", true)) {
        for (auto* toolbar : window.findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly)) {
            if (window.toolBarArea(toolbar) == Qt::TopToolBarArea &&
                    toolbar->objectName() != QStringLiteral("Tool Options")) {
                toolbar->hide();
            }
        }
    }
    auto* bar = new QToolBar(QStringLiteral("灵创 CAD 工作台"), &window);
    bar->setObjectName(QStringLiteral("LingChuangWorkbench"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setIconSize(QSize(18, 18));
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->setStyleSheet(QStringLiteral(
        "QToolBar#LingChuangWorkbench { background: #f0f3f7; border: 0; spacing: 4px; padding: 5px; }"
        "QToolBar#LingChuangWorkbench QToolButton { color: #18263b; padding: 6px 8px; font-weight: 600; }"
        "QToolBar#LingChuangWorkbench QToolButton:disabled { color: #64748b; }"
        "QToolBar#LingChuangWorkbench QToolButton:hover { background: #e1ecff; border-radius: 4px; }"));
    window.addToolBar(Qt::TopToolBarArea, bar);

    addAction(window, *bar, {"FileOpen", "打开"});
    addAction(window, *bar, {"FileSave", "保存"});
    bar->addSeparator();
    auto* viewMenu = addMenu(*bar, window, QStringLiteral("看图"), {
        {"ZoomAuto", "适应图纸"}, {"LayersToggleView", "切换图层可见性"},
        {"LeftDockAreaToggle", "显示或隐藏左栏"}, {"RightDockAreaToggle", "显示或隐藏右栏"}});
    viewMenu->addAction(QStringLiteral("查找文字"), &window, [&window]() { findDrawingText(window); });
    auto* measure = addMenu(*bar, window, QStringLiteral("测量"), {
        {"InfoDist", "两点距离"}, {"InfoTotalLength", "选区累计长度"},
        {"InfoArea", "多边形面积"}, {"InfoAngle3Points", "三点角度"},
        {"EntityInfo", "图元属性（半径、弧长）"}});
    measure->addAction(QStringLiteral("测量统计"), summary, [&window, summary]() {
        window.requestDockVisible(summary);
    });
    addMenu(*bar, window, QStringLiteral("编辑"), {
        {"EditUndo", "撤销"}, {"EditRedo", "重做"}, {"ModifyEntity", "修改图元属性和文字"},
        {"DrawLine", "直线"}, {"DrawCircleCR", "圆（圆心和半径）"}, {"DrawMText", "文字"},
        {"ModifyMove", "移动或复制"}, {"ModifyRotate", "旋转"}, {"ModifyScale", "缩放"},
        {"ModifyMirror", "镜像"}, {"BlocksExplode", "分解图块"}, {"ModifyDelete", "删除"}});

    auto* compare = addMenu(*bar, window, QStringLiteral("对比"), {});
    compare->addAction(QStringLiteral("并排看图"), &window, [&window]() {
        auto* mdi = window.findChild<QMdiArea*>();
        if (!mdi || mdi->subWindowList().size() < 2) {
            QMessageBox::information(&window, QStringLiteral("并排看图"),
                                     QStringLiteral("请先打开两张图纸。"));
            return;
        }
        if (mdi->viewMode() == QMdiArea::TabbedView) {
            window.slotToggleTab();
        }
        window.slotTileVertical();
    });
    compare->addAction(QStringLiteral("返回标签视图"), &window, [&window]() {
        auto* mdi = window.findChild<QMdiArea*>();
        if (mdi && mdi->viewMode() != QMdiArea::TabbedView) {
            window.slotToggleTab();
        }
    });

    auto* spacer = new QWidget(bar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(spacer);
    addMenu(*bar, window, QStringLiteral("导出"), {
        {"FilePrintPDF", "导出 PDF"}, {"FileExport", "导出图像"},
        {"FilePrintPreview", "打印预览"}, {"FilePrint", "打印"}, {"FileSaveAs", "另存 CAD 文件"}});

#ifdef Q_OS_WIN
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        auto* tray = new QSystemTrayIcon(QIcon(QStringLiteral(":/images/lingchuang-tray.ico")), &window);
        tray->setToolTip(QStringLiteral("灵创 CAD 工具箱"));
        auto* menu = new QMenu(&window);
        auto* restore = menu->addAction(QStringLiteral("显示主窗口"), &window, [&window]() {
            if (window.isMinimized()) {
                window.showNormal();
            }
            window.show();
            window.raise();
            window.QWidget::activateWindow();
        });
        addAction(window, *menu, {"FileOpen", "打开图纸"});
        addAction(window, *menu, {"FileQuit", "退出"});
        tray->setContextMenu(menu);
        QObject::connect(tray, &QSystemTrayIcon::activated, restore,
                         [restore](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger) {
                restore->trigger();
            }
        });
        tray->show();
    }
#endif
}
