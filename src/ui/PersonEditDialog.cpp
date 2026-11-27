/**
 * @file PersonEditDialog.cpp
 * @brief 人员信息编辑实现
 */

#include "ui/PersonEditDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QVBoxLayout>
#include <QVariant>

/**
 * @brief 构造：搭表单 → 填入原值 → 填班次下拉
 *
 * 班次下拉的第 0 项固定是"默认班次"（shiftId=0）；
 * 之后按 shiftsRef 顺序添加；最后按原记录的 shiftId 选中对应项。
 */
PersonEditDialog::PersonEditDialog(const PersonRecord &recordRef,
                                   const QVector<ShiftRecord> &shiftsRef,
                                   QWidget *parentPtr)
    : QDialog(parentPtr),
      m_record(recordRef)
{
    InitUi();

    m_nameEditPtr->setText(recordRef.name);
    m_employeeNoEditPtr->setText(recordRef.employeeNo);
    m_departmentEditPtr->setText(recordRef.department);

    m_shiftComboPtr->addItem(QStringLiteral("默认班次"), QVariant::fromValue<qint64>(0));
    for (const ShiftRecord &shiftRef : shiftsRef) {
        m_shiftComboPtr->addItem(shiftRef.name,
                                 QVariant::fromValue<qint64>(shiftRef.shiftId));
    }

    const int shiftIndex = m_shiftComboPtr->findData(QVariant::fromValue<qint64>(recordRef.shiftId));
    m_shiftComboPtr->setCurrentIndex(shiftIndex >= 0 ? shiftIndex : 0);
}

/**
 * @brief 搭建表单 + 确定/取消按钮
 */
void PersonEditDialog::InitUi()
{
    setWindowTitle(QStringLiteral("编辑人员"));
    resize(420, 240);

    auto *mainLayoutPtr = new QVBoxLayout(this);

    auto *formLayoutPtr = new QFormLayout();
    m_nameEditPtr = new QLineEdit(this);
    m_employeeNoEditPtr = new QLineEdit(this);
    m_departmentEditPtr = new QLineEdit(this);
    m_shiftComboPtr = new QComboBox(this);

    formLayoutPtr->addRow(QStringLiteral("姓名"), m_nameEditPtr);
    formLayoutPtr->addRow(QStringLiteral("工号"), m_employeeNoEditPtr);
    formLayoutPtr->addRow(QStringLiteral("部门"), m_departmentEditPtr);
    formLayoutPtr->addRow(QStringLiteral("班次"), m_shiftComboPtr);
    mainLayoutPtr->addLayout(formLayoutPtr);

    auto *buttonBoxPtr = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                              this);
    mainLayoutPtr->addWidget(buttonBoxPtr);

    connect(buttonBoxPtr, &QDialogButtonBox::accepted, this, &PersonEditDialog::accept);
    connect(buttonBoxPtr, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

/**
 * @brief 把表单值合入原始记录
 *
 * 以 m_record 为底（保留 personId/featureCount/isActive/createdAt），
 * 只覆盖用户可编辑的四个字段。
 */
PersonRecord PersonEditDialog::GetRecord() const
{
    PersonRecord record = m_record;
    record.name = m_nameEditPtr->text().trimmed();
    record.employeeNo = m_employeeNoEditPtr->text().trimmed();
    record.department = m_departmentEditPtr->text().trimmed();
    record.shiftId = m_shiftComboPtr->currentData().toLongLong();
    return record;
}

/**
 * @brief 确定前的唯一校验：姓名非空
 */
void PersonEditDialog::accept()
{
    if (m_nameEditPtr->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("姓名不能为空"));
        m_nameEditPtr->setFocus();
        return;
    }
    QDialog::accept();
}
