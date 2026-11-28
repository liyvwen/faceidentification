/**
 * @file PersonEditDialog.cpp
 * @brief 人员信息编辑实现
 */

#include "ui/PersonEditDialog.h"

#include "ui_PersonEditDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QVariant>

/**
 * @brief 构造：setupUi → 填原值 → 填班次下拉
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
    m_uiPtr = new Ui::PersonEditDialog();
    m_uiPtr->setupUi(this);

    InitUi();

    m_uiPtr->nameEdit->setText(recordRef.name);
    m_uiPtr->employeeNoEdit->setText(recordRef.employeeNo);
    m_uiPtr->departmentEdit->setText(recordRef.department);

    m_uiPtr->shiftCombo->addItem(QStringLiteral("默认班次"), QVariant::fromValue<qint64>(0));
    for (const ShiftRecord &shiftRef : shiftsRef) {
        m_uiPtr->shiftCombo->addItem(shiftRef.name,
                                     QVariant::fromValue<qint64>(shiftRef.shiftId));
    }

    const int shiftIndex =
        m_uiPtr->shiftCombo->findData(QVariant::fromValue<qint64>(recordRef.shiftId));
    m_uiPtr->shiftCombo->setCurrentIndex(shiftIndex >= 0 ? shiftIndex : 0);
}

PersonEditDialog::~PersonEditDialog()
{
    delete m_uiPtr;
}

/**
 * @brief 只连信号；控件、标题、尺寸都由 .ui 提供
 */
void PersonEditDialog::InitUi()
{
    connect(m_uiPtr->buttonBox, &QDialogButtonBox::accepted, this, &PersonEditDialog::accept);
    connect(m_uiPtr->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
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
    record.name = m_uiPtr->nameEdit->text().trimmed();
    record.employeeNo = m_uiPtr->employeeNoEdit->text().trimmed();
    record.department = m_uiPtr->departmentEdit->text().trimmed();
    record.shiftId = m_uiPtr->shiftCombo->currentData().toLongLong();
    return record;
}

/**
 * @brief 确定前的唯一校验：姓名非空
 */
void PersonEditDialog::accept()
{
    if (m_uiPtr->nameEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("姓名不能为空"));
        m_uiPtr->nameEdit->setFocus();
        return;
    }
    QDialog::accept();
}