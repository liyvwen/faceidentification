/**
 * @file PersonManagerDialog.cpp
 * @brief 人员管理实现
 *
 * 阅读提示：这个文件是标准的 Qt 表格增删改查，没有识别逻辑。
 * 值得关注的只有两点：
 * 1) 人员 ID 藏在表格第 0 列的 UserRole 里，界面只显示工号；
 * 2) 导入名单只建人、不采脸——这是"千人级录入工作流"的第一步。
 */

#include "ui/PersonManagerDialog.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextStream>
#include <QVBoxLayout>

#include "ui/PersonEditDialog.h"
#include "ui/ShiftDialog.h"

namespace
{
/**
 * @brief CSV 字段转义（与考勤导出的规则一致）
 */
QString CsvField(const QString &valueRef)
{
    if (valueRef.contains(QLatin1Char(',')) || valueRef.contains(QLatin1Char('"')) ||
        valueRef.contains(QLatin1Char('\n'))) {
        QString escaped = valueRef;
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(escaped);
    }
    return valueRef;
}
}

/**
 * @brief 构造：搭界面 → 读班次名 → 读人员列表
 */
PersonManagerDialog::PersonManagerDialog(FaceDatabase *faceDatabasePtr,
                                         AttendanceDatabase *attendanceDatabasePtr,
                                         QWidget *parentPtr)
    : QDialog(parentPtr),
      m_faceDatabasePtr(faceDatabasePtr),
      m_attendanceDatabasePtr(attendanceDatabasePtr)
{
    InitUi();
    RefreshShiftNames();
    RefreshTable();
}

/**
 * @brief 搭建界面
 *
 * 顶部：搜索、显示已停用、刷新；
 * 中部：7 列表格（工号/姓名/部门/班次/样本/状态/注册时间）；
 * 底部：编辑、停用/恢复、清空人脸、班次管理、导入名单、导出名单、关闭。
 */
void PersonManagerDialog::InitUi()
{
    setWindowTitle(QStringLiteral("人员管理"));
    resize(1020, 680);

    auto *mainLayoutPtr = new QVBoxLayout(this);

    auto *topLayoutPtr = new QHBoxLayout();
    m_searchEditPtr = new QLineEdit(this);
    m_searchEditPtr->setPlaceholderText(QStringLiteral("按姓名或工号搜索"));
    m_searchEditPtr->setClearButtonEnabled(true);
    m_showInactivePtr = new QCheckBox(QStringLiteral("显示已停用"), this);
    auto *refreshButtonPtr = new QPushButton(QStringLiteral("刷新"), this);

    topLayoutPtr->addWidget(m_searchEditPtr, 1);
    topLayoutPtr->addWidget(m_showInactivePtr);
    topLayoutPtr->addWidget(refreshButtonPtr);
    mainLayoutPtr->addLayout(topLayoutPtr);

    m_tablePtr = new QTableWidget(this);
    m_tablePtr->setColumnCount(7);
    m_tablePtr->setHorizontalHeaderLabels({QStringLiteral("工号"),
                                           QStringLiteral("姓名"),
                                           QStringLiteral("部门"),
                                           QStringLiteral("班次"),
                                           QStringLiteral("样本"),
                                           QStringLiteral("状态"),
                                           QStringLiteral("注册时间")});
    m_tablePtr->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tablePtr->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tablePtr->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tablePtr->setAlternatingRowColors(true);
    m_tablePtr->horizontalHeader()->setStretchLastSection(true);
    m_tablePtr->verticalHeader()->setVisible(false);
    mainLayoutPtr->addWidget(m_tablePtr, 1);

    auto *bottomLayoutPtr = new QHBoxLayout();
    auto *editButtonPtr = new QPushButton(QStringLiteral("编辑"), this);
    m_toggleActiveButtonPtr = new QPushButton(QStringLiteral("停用"), this);
    auto *clearFeaturesButtonPtr = new QPushButton(QStringLiteral("清空人脸"), this);
    auto *shiftButtonPtr = new QPushButton(QStringLiteral("班次管理"), this);
    auto *importButtonPtr = new QPushButton(QStringLiteral("导入名单"), this);
    auto *exportButtonPtr = new QPushButton(QStringLiteral("导出名单"), this);
    auto *closeButtonPtr = new QPushButton(QStringLiteral("关闭"), this);

    bottomLayoutPtr->addWidget(editButtonPtr);
    bottomLayoutPtr->addWidget(m_toggleActiveButtonPtr);
    bottomLayoutPtr->addWidget(clearFeaturesButtonPtr);
    bottomLayoutPtr->addWidget(shiftButtonPtr);
    bottomLayoutPtr->addWidget(importButtonPtr);
    bottomLayoutPtr->addWidget(exportButtonPtr);
    bottomLayoutPtr->addStretch(1);
    bottomLayoutPtr->addWidget(closeButtonPtr);
    mainLayoutPtr->addLayout(bottomLayoutPtr);

    m_summaryLabelPtr = new QLabel(this);
    m_summaryLabelPtr->setStyleSheet(QStringLiteral("color:#666;"));
    mainLayoutPtr->addWidget(m_summaryLabelPtr);

    connect(refreshButtonPtr, &QPushButton::clicked, this, &PersonManagerDialog::Click_refreshButton);
    connect(editButtonPtr, &QPushButton::clicked, this, &PersonManagerDialog::Click_editButton);
    connect(m_toggleActiveButtonPtr, &QPushButton::clicked,
            this, &PersonManagerDialog::Click_toggleActiveButton);
    connect(clearFeaturesButtonPtr, &QPushButton::clicked,
            this, &PersonManagerDialog::Click_clearFeaturesButton);
    connect(shiftButtonPtr, &QPushButton::clicked, this, &PersonManagerDialog::Click_shiftButton);
    connect(importButtonPtr, &QPushButton::clicked, this, &PersonManagerDialog::Click_importButton);
    connect(exportButtonPtr, &QPushButton::clicked, this, &PersonManagerDialog::Click_exportButton);
    connect(closeButtonPtr, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_searchEditPtr, &QLineEdit::textChanged,
            this, &PersonManagerDialog::RefreshTable);
    connect(m_showInactivePtr, &QCheckBox::stateChanged,
            this, &PersonManagerDialog::RefreshTable);
}

/**
 * @brief 读取班次 ID→名称映射
 *
 * 表格里显示班次名而不是 ID；班次被删后显示"已删除班次"。
 */
void PersonManagerDialog::RefreshShiftNames()
{
    m_shiftNames.clear();
    if (!m_attendanceDatabasePtr) {
        return;
    }

    const QVector<ShiftRecord> shifts = m_attendanceDatabasePtr->ListShifts();
    for (const ShiftRecord &shiftRef : shifts) {
        m_shiftNames.insert(shiftRef.shiftId, shiftRef.name);
    }
}

/**
 * @brief 刷新表格
 *
 * 列内容：
 * - 工号列隐藏 personId（UserRole），供操作按钮定位人员；
 * - 样本数为 0 时显示橙色，提示"还没录脸"；
 * - 状态列绿色=正常、灰色=已停用；
 * - 搜索关键字只控制行隐藏，不重新查库。
 */
void PersonManagerDialog::RefreshTable()
{
    m_records = m_faceDatabasePtr
                    ? m_faceDatabasePtr->ListPersons(m_showInactivePtr->isChecked())
                    : QVector<PersonRecord>();

    m_tablePtr->setRowCount(m_records.size());
    const QString keyword = m_searchEditPtr->text().trimmed();

    for (int rowIndex = 0; rowIndex < m_records.size(); ++rowIndex) {
        const PersonRecord &recordRef = m_records.at(rowIndex);

        QTableWidgetItem *employeeItemPtr = new QTableWidgetItem(recordRef.employeeNo);
        employeeItemPtr->setData(Qt::UserRole, recordRef.personId);
        m_tablePtr->setItem(rowIndex, 0, employeeItemPtr);
        m_tablePtr->setItem(rowIndex, 1, new QTableWidgetItem(recordRef.name));
        m_tablePtr->setItem(rowIndex, 2, new QTableWidgetItem(recordRef.department));

        const QString shiftName =
            (recordRef.shiftId > 0)
                ? m_shiftNames.value(recordRef.shiftId, QStringLiteral("已删除班次"))
                : QStringLiteral("默认班次");
        m_tablePtr->setItem(rowIndex, 3, new QTableWidgetItem(shiftName));

        QTableWidgetItem *sampleItemPtr =
            new QTableWidgetItem(QString::number(recordRef.featureCount));
        sampleItemPtr->setTextAlignment(Qt::AlignCenter);
        if (recordRef.featureCount == 0) {
            sampleItemPtr->setForeground(QColor(200, 80, 0));
        }
        m_tablePtr->setItem(rowIndex, 4, sampleItemPtr);

        QTableWidgetItem *statusItemPtr =
            new QTableWidgetItem(recordRef.isActive ? QStringLiteral("正常")
                                                    : QStringLiteral("已停用"));
        statusItemPtr->setForeground(recordRef.isActive ? QColor(0, 150, 80)
                                                        : QColor(160, 160, 160));
        m_tablePtr->setItem(rowIndex, 5, statusItemPtr);
        m_tablePtr->setItem(rowIndex, 6, new QTableWidgetItem(recordRef.createdAt));

        const bool isMatch =
            keyword.isEmpty() || recordRef.name.contains(keyword) ||
            recordRef.employeeNo.contains(keyword);
        m_tablePtr->setRowHidden(rowIndex, !isMatch);
    }

    m_tablePtr->resizeColumnsToContents();
    UpdateSummary();
}

/**
 * @brief 底部统计
 */
void PersonManagerDialog::UpdateSummary()
{
    int totalCount = m_records.size();
    int noFaceCount = 0;
    int inactiveCount = 0;
    for (const PersonRecord &recordRef : m_records) {
        if (recordRef.featureCount == 0) {
            ++noFaceCount;
        }
        if (!recordRef.isActive) {
            ++inactiveCount;
        }
    }

    m_summaryLabelPtr->setText(
        QStringLiteral("共 %1 人（已停用 %2），未录入人脸 %3 人")
            .arg(totalCount)
            .arg(inactiveCount)
            .arg(noFaceCount));
}

/**
 * @brief 取当前选中的人员
 *
 * 表格选中项可能包含多列，取第一个即可；用第 0 列的 personId 到 m_records 里找。
 */
const PersonRecord *PersonManagerDialog::SelectedRecord() const
{
    const QList<QTableWidgetItem *> selectedItems = m_tablePtr->selectedItems();
    if (selectedItems.isEmpty()) {
        return nullptr;
    }

    const int rowIndex = selectedItems.first()->row();
    QTableWidgetItem *idItemPtr = m_tablePtr->item(rowIndex, 0);
    if (!idItemPtr) {
        return nullptr;
    }
    const qint64 personId = idItemPtr->data(Qt::UserRole).toLongLong();

    for (const PersonRecord &recordRef : m_records) {
        if (recordRef.personId == personId) {
            return &recordRef;
        }
    }
    return nullptr;
}

/**
 * @brief 刷新：重新读班次名 + 人员列表
 */
void PersonManagerDialog::Click_refreshButton()
{
    RefreshShiftNames();
    RefreshTable();
}

/**
 * @brief 编辑人员
 *
 * 打开 PersonEditDialog（姓名/工号/部门/班次），确定后先做工号查重，
 * 再 UpdatePerson 写库并刷新表格。
 */
void PersonManagerDialog::Click_editButton()
{
    const PersonRecord *recordPtr = SelectedRecord();
    if (!recordPtr || !m_faceDatabasePtr) {
        return;
    }

    const QVector<ShiftRecord> shifts =
        m_attendanceDatabasePtr ? m_attendanceDatabasePtr->ListShifts()
                                : QVector<ShiftRecord>();

    PersonEditDialog dialog(*recordPtr, shifts, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    PersonRecord updated = dialog.GetRecord();
    if (!updated.employeeNo.isEmpty() &&
        m_faceDatabasePtr->HasEmployeeNo(updated.employeeNo, updated.personId)) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("该工号已被其他人员使用"));
        return;
    }

    if (!m_faceDatabasePtr->UpdatePerson(updated)) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("保存失败，请查看日志"));
        return;
    }
    RefreshTable();
}

/**
 * @brief 停用/恢复
 *
 * 按钮文字随选中行状态变化由 RefreshTable 决定；停用要二次确认，
 * 因为停用后该人立刻不再参与识别（但考勤记录与特征保留）。
 */
void PersonManagerDialog::Click_toggleActiveButton()
{
    const PersonRecord *recordPtr = SelectedRecord();
    if (!recordPtr || !m_faceDatabasePtr) {
        return;
    }

    const bool willDeactivate = recordPtr->isActive;
    if (willDeactivate) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("确认"),
            QStringLiteral("停用「%1」后该人员不再参与识别，考勤记录保留。是否继续？")
                .arg(recordPtr->name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }

    if (!m_faceDatabasePtr->SetPersonActive(recordPtr->personId, !willDeactivate)) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("操作失败"));
        return;
    }
    RefreshTable();
}

/**
 * @brief 清空人脸
 *
 * 删除该人所有特征（保留人员行）；之后必须重新录入才能被识别。
 */
void PersonManagerDialog::Click_clearFeaturesButton()
{
    const PersonRecord *recordPtr = SelectedRecord();
    if (!recordPtr || !m_faceDatabasePtr) {
        return;
    }
    if (recordPtr->featureCount == 0) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("该人员没有人脸样本"));
        return;
    }

    const auto answer = QMessageBox::question(
        this, QStringLiteral("确认"),
        QStringLiteral("清空「%1」的所有人脸样本？清空后需要重新录入才能识别。")
            .arg(recordPtr->name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }

    if (!m_faceDatabasePtr->RemoveAllFeatures(recordPtr->personId)) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("操作失败"));
        return;
    }
    RefreshTable();
}

/**
 * @brief 打开班次管理
 *
 * 班次存在考勤库（与人员库共用 SQLite 文件）；关闭后重新读班次名并刷新表格。
 */
void PersonManagerDialog::Click_shiftButton()
{
    if (!m_attendanceDatabasePtr) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("考勤库不可用"));
        return;
    }

    ShiftDialog dialog(m_attendanceDatabasePtr, this);
    dialog.exec();

    RefreshShiftNames();
    RefreshTable();
}

/**
 * @brief 导入名单 CSV
 *
 * 解析规则：
 * - 第一行若含"工号"或"姓名"视为表头跳过；
 * - 每行按逗号切分，至少要有工号和姓名；
 * - 工号已存在 -> 跳过并计数；
 * - 写入失败 -> 计为无效行。
 * 完成后汇总"新增/跳过/无效"三个数字。
 */
void PersonManagerDialog::Click_importButton()
{
    if (!m_faceDatabasePtr) {
        return;
    }

    const QString filePath = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入名单"), QDir::homePath(),
        QStringLiteral("CSV 文件 (*.csv);;所有文件 (*)"));
    if (filePath.isEmpty()) {
        return;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("失败"),
                             QStringLiteral("无法打开文件：%1").arg(file.errorString()));
        return;
    }

    QTextStream stream(&file);
    stream.setCodec("UTF-8");

    int addedCount = 0;
    int skippedCount = 0;
    int invalidCount = 0;
    bool isFirstLine = true;

    while (!stream.atEnd()) {
        const QString line = stream.readLine().trimmed();
        if (isFirstLine) {
            isFirstLine = false;
            // 表头识别：含"工号"或"姓名"就跳过
            if (line.contains(QStringLiteral("工号")) || line.contains(QStringLiteral("姓名"))) {
                continue;  // 跳过表头
            }
        }
        if (line.isEmpty()) {
            continue;
        }

        const QStringList fields = line.split(QLatin1Char(','));
        if (fields.size() < 2) {
            ++invalidCount;
            continue;
        }

        const QString employeeNo = fields.at(0).trimmed();
        const QString name = fields.at(1).trimmed();
        const QString department = (fields.size() > 2) ? fields.at(2).trimmed() : QString();

        if (employeeNo.isEmpty() || name.isEmpty()) {
            ++invalidCount;
            continue;
        }
        if (m_faceDatabasePtr->HasEmployeeNo(employeeNo)) {
            ++skippedCount;
            continue;
        }

        PersonInfo person;
        person.name = name;
        person.employeeNo = employeeNo;
        person.department = department;
        if (m_faceDatabasePtr->AddPersonWithoutFeatures(person) < 0) {
            ++invalidCount;
            continue;
        }
        ++addedCount;
    }

    file.close();
    RefreshTable();

    QMessageBox::information(
        this, QStringLiteral("导入完成"),
        QStringLiteral("新增 %1 人，跳过已存在 %2 人，无效行 %3 行。\n"
                       "请在「批量录入」中为这些人采集人脸。")
            .arg(addedCount)
            .arg(skippedCount)
            .arg(invalidCount));
}

/**
 * @brief 导出名单 CSV
 *
 * UTF-8 BOM 开头，Excel 可直接打开；字段用 CsvField 转义。
 */
void PersonManagerDialog::Click_exportButton()
{
    if (!m_faceDatabasePtr) {
        return;
    }

    const QString filePath = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出名单"), QDir::homePath() + QStringLiteral("/roster.csv"),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (filePath.isEmpty()) {
        return;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("失败"),
                             QStringLiteral("无法写入文件：%1").arg(file.errorString()));
        return;
    }

    file.write("\xEF\xBB\xBF");
    QTextStream stream(&file);
    stream.setCodec("UTF-8");
    stream << QStringLiteral("工号,姓名,部门,班次,样本数,状态,注册时间\n");

    const QVector<PersonRecord> records = m_faceDatabasePtr->ListPersons(true);
    for (const PersonRecord &recordRef : records) {
        const QString shiftName =
            (recordRef.shiftId > 0)
                ? m_shiftNames.value(recordRef.shiftId, QStringLiteral("已删除班次"))
                : QStringLiteral("默认班次");
        stream << CsvField(recordRef.employeeNo) << ','
               << CsvField(recordRef.name) << ','
               << CsvField(recordRef.department) << ','
               << CsvField(shiftName) << ','
               << recordRef.featureCount << ','
               << (recordRef.isActive ? QStringLiteral("正常") : QStringLiteral("已停用")) << ','
               << CsvField(recordRef.createdAt) << '\n';
    }

    stream.flush();
    file.close();

    QMessageBox::information(this, QStringLiteral("导出完成"),
                             QStringLiteral("已导出到：\n%1").arg(filePath));
}
