/**
 * @file ShiftDialog.h
 * @brief 班次管理：新增/修改/删除班次
 *
 * 阅读提示：班次 = 一组"上班时间/下班时间/迟到宽限"。
 * 人员可以指定班次；考勤状态（迟到/早退）按该班次的参数计算。
 * 数据存在考勤库（attendance_db）的 shift 表。
 *
 * 界面由 ShiftDialog.ui 定义，控件通过 m_uiPtr->控件名 访问。
 */

#pragma once

#include <QDialog>

class AttendanceDatabase;

namespace Ui
{
class ShiftDialog;
}

/**
 * @brief 班次管理对话框
 */
class ShiftDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief 构造：搭界面并读取班次列表
     */
    explicit ShiftDialog(AttendanceDatabase *databasePtr, QWidget *parentPtr = nullptr);

    ~ShiftDialog() override;

private:
    /** @brief 设置表格列头与信号连接（控件由 setupUi 创建） */
    void InitUi();

    /** @brief 重新读取班次并填表（班次 ID 挂在第 0 列的 UserRole） */
    void RefreshTable();

    /** @brief 槽：新增（清空表单，进入"新建"状态） */
    void Click_addButton();

    /** @brief 槽：保存（有选中则修改，无选中则新增） */
    void Click_saveButton();

    /** @brief 槽：删除选中班次（引用者回退到默认班次） */
    void Click_deleteButton();

    /**
     * @brief 选中行时把班次信息载入表单
     */
    void LoadSelectedShift();

    AttendanceDatabase *m_databasePtr = nullptr; ///< 考勤库（不拥有）
    Ui::ShiftDialog *m_uiPtr = nullptr;          ///< .ui 控件入口；析构时 delete

    qint64 m_selectedShiftId = -1;   ///< 当前编辑的班次 ID；-1 表示新建
};