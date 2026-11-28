/**
 * @file AttendanceDialog.cpp
 * @brief 考勤记录对话框实现
 */

#include "ui/AttendanceDialog.h"

#include "ui_AttendanceDialog.h"

#include <QAbstractItemView>
#include <QColor>
#include <QDate>
#include <QDateEdit>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>

#include "db/AttendanceDatabase.h"

/**
 * @brief 构造：setupUi + 表格列头/日期初值/信号 + 查询
 */
AttendanceDialog::AttendanceDialog(AttendanceDatabase *databasePtr, QWidget *parentPtr)
    : QDialog(parentPtr),
      m_databasePtr(databasePtr)
{
    m_uiPtr = new Ui::AttendanceDialog();
    m_uiPtr->setupUi(this);

    InitUi();
    RefreshTable();
}

AttendanceDialog::~AttendanceDialog()
{
    delete m_uiPtr;
}

/**
 * @brief 表格列头、日期默认当天、样式与信号连接
 *
 * 顶部：从/到日期 + 刷新 + 导出；
 * 中部：7 列表格；
 * 底部：记录数 + 关闭。
 */
void AttendanceDialog::InitUi()
{
    m_uiPtr->table->setColumnCount(7);
    m_uiPtr->table->setHorizontalHeaderLabels({QStringLiteral("日期"),
                                               QStringLiteral("工号"),
                                               QStringLiteral("姓名"),
                                               QStringLiteral("部门"),
                                               QStringLiteral("上班"),
                                               QStringLiteral("下班"),
                                               QStringLiteral("状态")});
    m_uiPtr->table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_uiPtr->table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_uiPtr->table->setAlternatingRowColors(true);
    m_uiPtr->table->horizontalHeader()->setStretchLastSection(true);
    m_uiPtr->table->verticalHeader()->setVisible(false);

    m_uiPtr->fromDateEdit->setDate(QDate::currentDate());
    m_uiPtr->toDateEdit->setDate(QDate::currentDate());

    m_uiPtr->summaryLabel->setStyleSheet(QStringLiteral("color:#666;"));

    connect(m_uiPtr->refreshButton, &QPushButton::clicked,
            this, &AttendanceDialog::Click_refreshButton);
    connect(m_uiPtr->exportButton, &QPushButton::clicked,
            this, &AttendanceDialog::Click_exportButton);
    connect(m_uiPtr->closeButton, &QPushButton::clicked,
            this, &QDialog::accept);
}

/**
 * @brief 查询并填表
 *
 * 每条记录一人一天；上班/下班为空说明缺卡；
 * 状态列用颜色快速区分正常与异常。
 */
void AttendanceDialog::RefreshTable()
{
    if (!m_databasePtr) {
        m_uiPtr->table->setRowCount(0);
        m_uiPtr->summaryLabel->setText(QStringLiteral("考勤库不可用"));
        return;
    }

    const QVector<AttendanceRecord> records =
        m_databasePtr->QueryDailyRecords(m_uiPtr->fromDateEdit->date(),
                                         m_uiPtr->toDateEdit->date());

    m_uiPtr->table->setRowCount(records.size());

    for (int rowIndex = 0; rowIndex < records.size(); ++rowIndex) {
        const AttendanceRecord &recordRef = records.at(rowIndex);

        m_uiPtr->table->setItem(rowIndex, 0, new QTableWidgetItem(recordRef.checkDate));
        m_uiPtr->table->setItem(rowIndex, 1, new QTableWidgetItem(recordRef.employeeNo));
        m_uiPtr->table->setItem(rowIndex, 2, new QTableWidgetItem(recordRef.personName));
        m_uiPtr->table->setItem(rowIndex, 3, new QTableWidgetItem(recordRef.department));
        m_uiPtr->table->setItem(rowIndex, 4, new QTableWidgetItem(recordRef.checkInTime));
        m_uiPtr->table->setItem(rowIndex, 5, new QTableWidgetItem(recordRef.checkOutTime));

        auto *statusItemPtr = new QTableWidgetItem(recordRef.statusText);
        if (recordRef.statusText == QStringLiteral("正常")) {
            statusItemPtr->setForeground(QColor(0, 150, 80));   // 绿色
        } else {
            statusItemPtr->setForeground(QColor(200, 80, 0));   // 橙色
        }
        m_uiPtr->table->setItem(rowIndex, 6, statusItemPtr);
    }

    m_uiPtr->table->resizeColumnsToContents();
    m_uiPtr->summaryLabel->setText(QStringLiteral("共 %1 条记录").arg(records.size()));
}

/** @brief 刷新 */
void AttendanceDialog::Click_refreshButton()
{
    RefreshTable();
}

/**
 * @brief 导出 CSV
 *
 * 默认导出目录：存在 /media/pi（常见 U 盘挂载点）就用它，否则首页目录。
 * 实际写文件由 AttendanceDatabase::ExportCsv 完成。
 */
void AttendanceDialog::Click_exportButton()
{
    if (!m_databasePtr) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("考勤库不可用"));
        return;
    }

    QString defaultDirectory = QDir::homePath();
    if (QDir(QStringLiteral("/media/pi")).exists()) {
        defaultDirectory = QStringLiteral("/media/pi");
    }

    const QString defaultFileName =
        QStringLiteral("attendance_%1_%2.csv")
            .arg(m_uiPtr->fromDateEdit->date().toString(QStringLiteral("yyyyMMdd")),
                 m_uiPtr->toDateEdit->date().toString(QStringLiteral("yyyyMMdd")));

    const QString filePath = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出考勤 CSV"),
        QDir(defaultDirectory).filePath(defaultFileName),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (filePath.isEmpty()) {
        return;
    }

    QString errorMessage;
    if (!m_databasePtr->ExportCsv(m_uiPtr->fromDateEdit->date(),
                                  m_uiPtr->toDateEdit->date(),
                                  filePath, errorMessage)) {
        QMessageBox::warning(this, QStringLiteral("导出失败"), errorMessage);
        return;
    }

    QMessageBox::information(this, QStringLiteral("导出成功"),
                             QStringLiteral("已导出到：\n%1").arg(filePath));
}