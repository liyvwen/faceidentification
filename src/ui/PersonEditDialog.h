/**
 * @file PersonEditDialog.h
 * @brief 人员信息编辑
 *
 * 阅读提示：一个很小的表单对话框，只改姓名/工号/部门/班次，
 * 不涉及人脸特征（特征由"清空人脸"和"录入"管理）。
 *
 * 界面由 PersonEditDialog.ui 定义，代码里只持有 Ui::PersonEditDialog 入口，
 * 控件一律通过 m_uiPtr->控件名 访问，不单独映射成员变量。
 */

#pragma once

#include <QDialog>
#include <QVector>

#include "db/AttendanceDatabase.h"
#include "db/FaceDatabase.h"

namespace Ui
{
class PersonEditDialog;
}

/**
 * @brief 人员编辑对话框
 */
class PersonEditDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief 构造：把传入的人员记录填进表单，班次下拉框列出所有班次
     * @param recordRef 待编辑人员（拷贝保存，确定时以表单值为准）
     * @param shiftsRef 可选班次列表（第一项固定为"默认班次"）
     */
    PersonEditDialog(const PersonRecord &recordRef,
                     const QVector<ShiftRecord> &shiftsRef,
                     QWidget *parentPtr = nullptr);

    ~PersonEditDialog() override;

    /**
     * @brief 获取编辑后的人员信息（姓名/工号/部门/班次）
     */
    PersonRecord GetRecord() const;

protected:
    /**
     * @brief 确定前校验：姓名不能为空
     */
    void accept() override;

private:
    /** @brief 只做信号连接（控件由 .ui 的 setupUi 创建） */
    void InitUi();

    PersonRecord m_record;                  ///< 原始记录（保留 personId 等未编辑字段）
    Ui::PersonEditDialog *m_uiPtr = nullptr;///< .ui 控件入口；析构时 delete
};