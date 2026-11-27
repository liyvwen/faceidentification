/**
 * @file ShiftDialog.cpp
 * @brief 班次管理实现
 */

#include "ui/ShiftDialog.h"

#include <QAbstractItemView>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTime>
#include <QTimeEdit>
#include <QVBoxLayout>

#include "db/AttendanceDatabase.h"

/**
 * @brief 构造
 */
ShiftDialog::ShiftDialog(AttendanceDatabase *databasePtr, QWidget *parentPtr)
    : QDialog(parentPtr),
      m_databasePtr(databasePtr)
{
    InitUi();
    RefreshTable();
}

/**
 * @brief 搭建界面
 *
 * 上方表格展示现有班次；下方表单用于新增/修改；
 * 按钮：新增 / 保存 / 删除 / 关闭。
 */
void ShiftDialog::InitUi()
{
    setWindowTitle(QStringLiteral("班次管理"));
    resize(760, 520);

    auto *mainLayoutPtr = new QVBoxLayout(this);

    m_tablePtr = new QTableWidget(this);
    m_tablePtr->setColumnCount(4);
    m_tablePtr->setHorizontalHeaderLabels({QStringLiteral("班次"),
                                           QStringLiteral("上班"),
                                           QStringLiteral("下班"),
                                           QStringLiteral("迟到宽限(分钟)")});
    m_tablePtr->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tablePtr->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tablePtr->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tablePtr->horizontalHeader()->setStretchLastSection(true);
    m_tablePtr->verticalHeader()->setVisible(false);
    mainLayoutPtr->addWidget(m_tablePtr, 1);

    auto *formLayoutPtr = new QFormLayout();
    m_nameEditPtr = new QLineEdit(this);
    m_startEditPtr = new QTimeEdit(this);
    m_startEditPtr->setDisplayFormat(QStringLiteral("HH:mm"));
    m_endEditPtr = new QTimeEdit(this);
    m_endEditPtr->setDisplayFormat(QStringLiteral("HH:mm"));
    m_graceSpinPtr = new QSpinBox(this);
    m_graceSpinPtr->setRange(0, 120);

    formLayoutPtr->addRow(QStringLiteral("班次名称"), m_nameEditPtr);
    formLayoutPtr->addRow(QStringLiteral("上班时间"), m_startEditPtr);
    formLayoutPtr->addRow(QStringLiteral("下班时间"), m_endEditPtr);
    formLayoutPtr->addRow(QStringLiteral("迟到宽限"), m_graceSpinPtr);
    mainLayoutPtr->addLayout(formLayoutPtr);

    auto *buttonLayoutPtr = new QHBoxLayout();
    auto *addButtonPtr = new QPushButton(QStringLiteral("新增"), this);
    m_saveButtonPtr = new QPushButton(QStringLiteral("保存"), this);
    m_deleteButtonPtr = new QPushButton(QStringLiteral("删除"), this);
    auto *closeButtonPtr = new QPushButton(QStringLiteral("关闭"), this);

    buttonLayoutPtr->addWidget(addButtonPtr);
    buttonLayoutPtr->addWidget(m_saveButtonPtr);
    buttonLayoutPtr->addWidget(m_deleteButtonPtr);
    buttonLayoutPtr->addStretch(1);
    buttonLayoutPtr->addWidget(closeButtonPtr);
    mainLayoutPtr->addLayout(buttonLayoutPtr);

    connect(addButtonPtr, &QPushButton::clicked, this, &ShiftDialog::Click_addButton);
    connect(m_saveButtonPtr, &QPushButton::clicked, this, &ShiftDialog::Click_saveButton);
    connect(m_deleteButtonPtr, &QPushButton::clicked, this, &ShiftDialog::Click_deleteButton);
    connect(closeButtonPtr, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_tablePtr, &QTableWidget::itemSelectionChanged, this, &ShiftDialog::LoadSelectedShift);

    m_deleteButtonPtr->setEnabled(false);   // 没选中时不能删
}

/**
 * @brief 重新读取并填表
 *
 * 每次刷新都清空选中状态和删除按钮，避免"列表变了但删除还指向旧 ID"。
 */
void ShiftDialog::RefreshTable()
{
    m_selectedShiftId = -1;
    m_deleteButtonPtr->setEnabled(false);

    const QVector<ShiftRecord> shifts =
        m_databasePtr ? m_databasePtr->ListShifts() : QVector<ShiftRecord>();

    m_tablePtr->setRowCount(shifts.size());
    for (int rowIndex = 0; rowIndex < shifts.size(); ++rowIndex) {
        const ShiftRecord &shiftRef = shifts.at(rowIndex);
        m_tablePtr->setItem(rowIndex, 0, new QTableWidgetItem(shiftRef.name));
        m_tablePtr->setItem(rowIndex, 1, new QTableWidgetItem(shiftRef.workStart));
        m_tablePtr->setItem(rowIndex, 2, new QTableWidgetItem(shiftRef.workEnd));
        m_tablePtr->setItem(rowIndex, 3,
                            new QTableWidgetItem(QString::number(shiftRef.lateGraceMinutes)));

        // 把班次 ID 挂在第一列
        m_tablePtr->item(rowIndex, 0)->setData(Qt::UserRole, shiftRef.shiftId);
    }
    m_tablePtr->resizeColumnsToContents();
}

/**
 * @brief 选中行 → 载入表单
 *
 * 从表格文字里解析时间；所有字段都能解析时才填入对应控件。
 */
void ShiftDialog::LoadSelectedShift()
{
    const QList<QTableWidgetItem *> selectedItems = m_tablePtr->selectedItems();
    if (selectedItems.isEmpty()) {
        return;
    }

    const int rowIndex = selectedItems.first()->row();
    QTableWidgetItem *idItemPtr = m_tablePtr->item(rowIndex, 0);
    if (!idItemPtr) {
        return;
    }

    m_selectedShiftId = idItemPtr->data(Qt::UserRole).toLongLong();
    m_nameEditPtr->setText(m_tablePtr->item(rowIndex, 0)->text());

    const QTime startTime =
        QTime::fromString(m_tablePtr->item(rowIndex, 1)->text(), QStringLiteral("HH:mm"));
    if (startTime.isValid()) {
        m_startEditPtr->setTime(startTime);
    }
    const QTime endTime =
        QTime::fromString(m_tablePtr->item(rowIndex, 2)->text(), QStringLiteral("HH:mm"));
    if (endTime.isValid()) {
        m_endEditPtr->setTime(endTime);
    }
    m_graceSpinPtr->setValue(m_tablePtr->item(rowIndex, 3)->text().toInt());
    m_deleteButtonPtr->setEnabled(m_selectedShiftId > 0);
}

/**
 * @brief 进入新建状态
 *
 * 清空选中、清空名称、时间重置为 09:00-18:00、宽限 5 分钟。
 */
void ShiftDialog::Click_addButton()
{
    m_selectedShiftId = -1;
    m_tablePtr->clearSelection();
    m_nameEditPtr->clear();
    m_nameEditPtr->setFocus();
    m_startEditPtr->setTime(QTime(9, 0));
    m_endEditPtr->setTime(QTime(18, 0));
    m_graceSpinPtr->setValue(5);
    m_deleteButtonPtr->setEnabled(false);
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

    const QString name = m_nameEditPtr->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请填写班次名称"));
        return;
    }

    ShiftRecord record;
    record.name = name;
    record.workStart = m_startEditPtr->time().toString(QStringLiteral("HH:mm"));
    record.workEnd = m_endEditPtr->time().toString(QStringLiteral("HH:mm"));
    record.lateGraceMinutes = m_graceSpinPtr->value();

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
