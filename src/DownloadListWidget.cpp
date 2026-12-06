#include "DownloadListWidget.h"
#include "DownloadItemWidget.h"
#include "ui_DownloadListWidget.h"

#include <QEvent>

#include <QTabBar>

DownloadListWidget::DownloadListWidget(QWidget* parent) : QWidget(parent), ui(new Ui::DownloadListWidget)
{
    ui->setupUi(this);
    ui->tabWidget->setCurrentIndex(0);
    ui->tabWidget->tabBar()->setDrawBase(false);
    ui->tabWidget->tabBar()->setExpanding(false);
    for (auto* list : {ui->downloadingListWidget, ui->completedListWidget}) {
        list->setSelectionMode(QAbstractItemView::NoSelection);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        list->setSpacing(4);
    }
    connect(ui->emptyNewButton, &QPushButton::clicked, this, &DownloadListWidget::newDownloadRequested);
    refreshEmptyStates();
}

DownloadListWidget::~DownloadListWidget() { delete ui; }

void DownloadListWidget::updateTask(const DownloadTaskRecord& task)
{
    auto* list = task.state == DownloadTaskState::Completed ? ui->completedListWidget : ui->downloadingListWidget;
    if (const auto it = rows_.constFind(task.id); it != rows_.cend()) {
        if (it->list == list) {
            it->widget->setTask(task);
            return;
        }
        removeTask(task.id);
    }
    auto* item = new QListWidgetItem(list);
    auto* widget = new DownloadItemWidget(task, list);
    // The list determines the width; a filename must not widen the scroll area.
    item->setSizeHint(QSize(0, widget->sizeHint().expandedTo(widget->minimumSize()).height()));
    list->setItemWidget(item, widget);
    rows_.insert(task.id, {list, item, widget});
    refreshEmptyStates();
    connect(widget, &DownloadItemWidget::toggleRequested, this, &DownloadListWidget::toggleRequested);
    connect(widget, &DownloadItemWidget::removeRequested, this, &DownloadListWidget::removeRequested);
}

void DownloadListWidget::updateProgress(const DownloadTaskRecord& task, double speed)
{
    if (const auto it = rows_.constFind(task.id); it != rows_.cend())
        it->widget->setTask(task, speed);
}

void DownloadListWidget::removeTask(const QString& id)
{
    const auto it = rows_.find(id);
    if (it == rows_.end())
        return;
    const auto row = it.value();
    rows_.erase(it);
    row.list->removeItemWidget(row.item);
    delete row.list->takeItem(row.list->row(row.item));
    refreshEmptyStates();
}

void DownloadListWidget::refreshEmptyStates()
{
    ui->DownloadingState->setCurrentWidget(ui->downloadingListWidget->count() > 0
        ? static_cast<QWidget*>(ui->DownloadingListPage) : ui->DownloadingEmptyPage);
    ui->CompletedState->setCurrentWidget(ui->completedListWidget->count() > 0
        ? static_cast<QWidget*>(ui->CompletedListPage) : ui->CompletedEmptyPage);
}

void DownloadListWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        ui->retranslateUi(this);
}
