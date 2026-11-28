/**
 * @file ShiftDialog.cpp
 * @brief 班次管理实现
 */

#include "ui/ShiftDialog.h"

#include "ui_ShiftDialog.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QMessageBox>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTime>
#include <QTimeEdit>

#include "db/AttendanceDatabase.h"

/**
 * @brief 构造：setupUi → 表格列头/信号 → 读表
 */
ShiftDialog::ShiftDialog(AttendanceDatabase *databasePtr, QWidget *parentPtr)
    : QDialog(parentPtr),
      m_databasePtr(databasePtr)
{
    m_uiPtr = new Ui::ShiftDialog();
    m_uiPtr->setupUi(this);

    InitUi();
    RefreshTable();
}

ShiftDialog::~ShiftDialog()
{
    delete m_uiPtr;
}

/**
 * @brief 表格列头、只读/整行选择、信号连接
 *
 * 上方表格展示现有班次；下方表单用于新增/修改；
 * 按钮：新增 / 保存 / 删除 / 关闭。
 */
void ShiftDialog::InitUi()
{
    m_uiPtr->table->setColumnCount(4);
    m_uiPtr->table->setHorizontalHeaderLabels({QStringLiteral("班次"),
                                               QStringLiteral("上班"),
                                               QStringLiteral("下班"),
                                               QStringLiteral("迟到宽限(分钟)")});
    m_uiPtr->table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_uiPtr->table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_uiPtr->table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_uiPtr->table->horizontalHeader()->setStretchLastSection(true);
    m_uiPtr->table->verticalHeader()->setVisible(false);

    connect(m_uiPtr->addButton, &QPushButton::clicked, this, &ShiftDialog::Click_addButton);
    connect(m_uiPtr->saveButton, &QPushButton::clicked, this, &ShiftDialog::Click_saveButton);
    connect(m_uiPtr->deleteButton, &QPushButton::clicked, this, &ShiftDialog::Click_deleteButton);
    connect(m_uiPtr->closeButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_uiPtr->table, &QTableWidget::itemSelectionChanged,
            this, &ShiftDialog::LoadSelectedShift);

    m_uiPtr->deleteButton->setEnabled(false);   // 没选中时不能删
}

/**
 * @brief 重新读取并填表
 *
 * 每次刷新都清空选中状态和删除按钮，避免"列表变了但删除还指向旧 ID"。
 */
void ShiftDialog::RefreshTable()
{
    m_selectedShiftId = -1;
    m_uiPtr->deleteButton->setEnabled(false);

    const QVector<ShiftRecord> shifts =
        m_databasePtr ? m_databasePtr->ListShifts() : QVector<ShiftRecord>();

    m_uiPtr->table->setRowCount(shifts.size());
    for (int rowIndex = 0; rowIndex < shifts.size(); ++rowIndex) {
        const ShiftRecord &shiftRef = shifts.at(rowIndex);
        m_uiPtr->table->setItem(rowIndex, 0, new QTableWidgetItem(shiftRef.name));
        m_uiPtr->table->setItem(rowIndex, 1, new QTableWidgetItem(shiftRef.workStart));
        m_uiPtr->table->setItem(rowIndex, 2, new QTableWidgetItem(shiftRef.workEnd));
        m_uiPtr->table->setItem(rowIndex, 3,
                                new QTableWidgetItem(QString::number(shiftRef.lateGraceMinutes)));

        // 把班次 ID 挂在第一列
        m_uiPtr->table->item(rowIndex, 0)->setData(Qt::UserRole, shiftRef.shiftId);
    }
    m_uiPtr->table->resizeColumnsToContents();
}

/**
 * @brief 选中行 → 载入表单
 *
 * 从表格文字里解析时间；所有字段都能解析时才填入对应控件。
 */
void ShiftDialog::LoadSelectedShift()
{
    const QList<QTableWidgetItem *> selectedItems = m_uiPtr->table->selectedItems();
    if (selectedItems.isEmpty()) {
        return;
    }

    const int rowIndex = selectedItems.first()->row();
    QTableWidgetItem *idItemPtr = m_uiPtr->table->item(rowIndex, 0);
    if (!idItemPtr) {
        return;
    }

    m_selectedShiftId = idItemPtr->data(Qt::UserRole).toLongLong();
    m_uiPtr->nameEdit->setText(m_uiPtr->table->item(rowIndex, 0)->text());

    const QTime startTime =
        QTime::fromString(m_uiPtr->table->item(rowIndex, 1)->text(), QStringLiteral("HH:mm"));
    if (startTime.isValid()) {
        m_uiPtr->startEdit->setTime(startTime);
    }
    const QTime endTime =
        QTime::fromString(m_uiPtr->table->item(rowIndex, 2)->text(), QStringLiteral("HH:mm"));
    if (endTime.isValid()) {
        m_uiPtr->endEdit->setTime(endTime);
    }
    m_uiPtr->graceSpin->setValue(m_uiPtr->table->item(rowIndex, 3)->text().toInt());
    m_uiPtr->deleteButton->setEnabled(m_selectedShiftId > 0);
}

/**
 * @brief 进入新建状态
 *
 * 清空选中、清空名称、时间重置为 09:00-18:00、宽限 5 分钟。
 */
void ShiftDialog::Click_addButton()
{
    m_selectedShiftId = -1;
    m_uiPtr->table->clearSelection();
    m_uiPtr->nameEdit->clear();
    m_uiPtr->nameEdit->setFocus();
    m_uiPtr->startEdit->setTime(QTime(9, 0));
    m_uiPtr->endEdit->setTime(QTime(18, 0));
    m_uiPtr->graceSpin->setValue(5);
    m_uiPtr->deleteButton->setEnabled(false);
}

/**
 * @brief 保存
 *
 * m_selectedShiftId > 0 -> UpdateShift；否则 AddShift。
 * 名称必填；保存后重新读表（同时清空选中）。
 */
void ShiftDialog::Click_saveButton()
{
    if (!m_databasePtr) {
        return;
    }

    const QString name = m_uiPtr->nameEdit->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请填写班次名称"));
        return;
    }

    ShiftRecord record;
    record.name = name;
    record.workStart = m_uiPtr->startEdit->time().toString(QStringLiteral("HH:mm"));
    record.workEnd = m_uiPtr->endEdit->time().toString(QStringLiteral("HH:mm"));
    record.lateGraceMinutes = m_uiPtr->graceSpin->value();

    bool isSuccess = false;
    if (m_selectedShiftId > 0) {
        record.shiftId = m_selectedShiftId;
        isSuccess = m_databasePtr->UpdateShift(record);
    } else {
        isSuccess = m_databasePtr->AddShift(record);
    }

    if (!isSuccess) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("保存班次失败，请查看日志"));
        return;
    }

    RefreshTable();
}

/**
 * @brief 删除选中班次
 *
 * 二次确认；数据库层会把引用该班次的人员 shift_id 清 0（回退默认班次）。
 */
void ShiftDialog::Click_deleteButton()
{
    if (!m_databasePtr || m_selectedShiftId <= 0) {
        return;
    }

    const auto answer = QMessageBox::question(
        this, QStringLiteral("确认"),
        QStringLiteral("删除该班次？引用该班次的人员会回退到默认班次。"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }

    if (!m_databasePtr->DeleteShift(m_selectedShiftId)) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("删除班次失败"));
        return;
    }

    RefreshTable();
}