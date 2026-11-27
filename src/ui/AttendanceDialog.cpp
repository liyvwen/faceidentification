/**
 * @file AttendanceDialog.cpp
 * @brief 考勤记录对话框实现
 */

#include "ui/AttendanceDialog.h"

#include <QAbstractItemView>
#include <QColor>
#include <QDate>
#include <QDateEdit>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include "db/AttendanceDatabase.h"

/**
 * @brief 构造：搭界面 + 查询
 */
AttendanceDialog::AttendanceDialog(AttendanceDatabase *databasePtr, QWidget *parentPtr)
    : QDialog(parentPtr),
      m_databasePtr(databasePtr)
{
    InitUi();
    RefreshTable();
}

/**
 * @brief 搭建界面
 *
 * 顶部：从/到日期 + 刷新 + 导出；
 * 中部：7 列表格；
 * 底部：记录数 + 关闭。
 */
void AttendanceDialog::InitUi()
{
    setWindowTitle(QStringLiteral("考勤记录"));
    resize(1000, 640);

    auto *mainLayoutPtr = new QVBoxLayout(this);
    mainLayoutPtr->setContentsMargins(12, 12, 12, 12);
    mainLayoutPtr->setSpacing(10);

    auto *filterLayoutPtr = new QHBoxLayout();

    m_fromDateEditPtr = new QDateEdit(QDate::currentDate(), this);
    m_fromDateEditPtr->setCalendarPopup(true);
    m_fromDateEditPtr->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));

    m_toDateEditPtr = new QDateEdit(QDate::currentDate(), this);
    m_toDateEditPtr->setCalendarPopup(true);
    m_toDateEditPtr->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));

    auto *refreshButtonPtr = new QPushButton(QStringLiteral("刷新"), this);
    auto *exportButtonPtr = new QPushButton(QStringLiteral("导出 CSV"), this);

    filterLayoutPtr->addWidget(new QLabel(QStringLiteral("从"), this));
    filterLayoutPtr->addWidget(m_fromDateEditPtr);
    filterLayoutPtr->addWidget(new QLabel(QStringLiteral("到"), this));
    filterLayoutPtr->addWidget(m_toDateEditPtr);
    filterLayoutPtr->addStretch(1);
    filterLayoutPtr->addWidget(refreshButtonPtr);
    filterLayoutPtr->addWidget(exportButtonPtr);
    mainLayoutPtr->addLayout(filterLayoutPtr);

    m_tablePtr = new QTableWidget(this);
    m_tablePtr->setColumnCount(7);
    m_tablePtr->setHorizontalHeaderLabels({QStringLiteral("日期"),
                                           QStringLiteral("工号"),
                                           QStringLiteral("姓名"),
                                           QStringLiteral("部门"),
                                           QStringLiteral("上班"),
                                           QStringLiteral("下班"),
                                           QStringLiteral("状态")});
    m_tablePtr->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tablePtr->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tablePtr->setAlternatingRowColors(true);
    m_tablePtr->horizontalHeader()->setStretchLastSection(true);
    m_tablePtr->verticalHeader()->setVisible(false);
    mainLayoutPtr->addWidget(m_tablePtr, 1);

    auto *bottomLayoutPtr = new QHBoxLayout();
    m_summaryLabelPtr = new QLabel(this);
    m_summaryLabelPtr->setStyleSheet(QStringLiteral("color:#666;"));
    auto *closeButtonPtr = new QPushButton(QStringLiteral("关闭"), this);
    bottomLayoutPtr->addWidget(m_summaryLabelPtr, 1);
    bottomLayoutPtr->addWidget(closeButtonPtr);
    mainLayoutPtr->addLayout(bottomLayoutPtr);

    connect(refreshButtonPtr, &QPushButton::clicked,
            this, &AttendanceDialog::Click_refreshButton);
    connect(exportButtonPtr, &QPushButton::clicked,
            this, &AttendanceDialog::Click_exportButton);
    connect(closeButtonPtr, &QPushButton::clicked,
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
        m_tablePtr->setRowCount(0);
        m_summaryLabelPtr->setText(QStringLiteral("考勤库不可用"));
        return;
    }

    const QVector<AttendanceRecord> records =
        m_databasePtr->QueryDailyRecords(m_fromDateEditPtr->date(), m_toDateEditPtr->date());

    m_tablePtr->setRowCount(records.size());

    for (int rowIndex = 0; rowIndex < records.size(); ++rowIndex) {
        const AttendanceRecord &recordRef = records.at(rowIndex);

        m_tablePtr->setItem(rowIndex, 0, new QTableWidgetItem(recordRef.checkDate));
        m_tablePtr->setItem(rowIndex, 1, new QTableWidgetItem(recordRef.employeeNo));
        m_tablePtr->setItem(rowIndex, 2, new QTableWidgetItem(recordRef.personName));
        m_tablePtr->setItem(rowIndex, 3, new QTableWidgetItem(recordRef.department));
        m_tablePtr->setItem(rowIndex, 4, new QTableWidgetItem(recordRef.checkInTime));
        m_tablePtr->setItem(rowIndex, 5, new QTableWidgetItem(recordRef.checkOutTime));

        auto *statusItemPtr = new QTableWidgetItem(recordRef.statusText);
        if (recordRef.statusText == QStringLiteral("正常")) {
            statusItemPtr->setForeground(QColor(0, 150, 80));   // 绿色
        } else {
            statusItemPtr->setForeground(QColor(200, 80, 0));   // 橙色
        }
        m_tablePtr->setItem(rowIndex, 6, statusItemPtr);
    }

    m_tablePtr->resizeColumnsToContents();
    m_summaryLabelPtr->setText(QStringLiteral("共 %1 条记录").arg(records.size()));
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
            .arg(m_fromDateEditPtr->date().toString(QStringLiteral("yyyyMMdd")),
                 m_toDateEditPtr->date().toString(QStringLiteral("yyyyMMdd")));

    const QString filePath = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出考勤 CSV"),
        QDir(defaultDirectory).filePath(defaultFileName),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (filePath.isEmpty()) {
        return;
    }

    QString errorMessage;
    if (!m_databasePtr->ExportCsv(m_fromDateEditPtr->date(), m_toDateEditPtr->date(),
                                  filePath, errorMessage)) {
        QMessageBox::warning(this, QStringLiteral("导出失败"), errorMessage);
        return;
    }

    QMessageBox::information(this, QStringLiteral("导出成功"),
                             QStringLiteral("已导出到：\n%1").arg(filePath));
}
