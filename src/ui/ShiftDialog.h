/**
 * @file ShiftDialog.h
 * @brief 班次管理：新增/修改/删除班次
 *
 * 阅读提示：班次 = 一组"上班时间/下班时间/迟到宽限"。
 * 人员可以指定班次；考勤状态（迟到/早退）按该班次的参数计算。
 * 数据存在考勤库（attendance_db）的 shift 表。
 */

#pragma once

#include <QDialog>

class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimeEdit;
class AttendanceDatabase;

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

private:
    /** @brief 搭建界面：班次表格 + 编辑表单 + 按钮 */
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

    QTableWidget *m_tablePtr = nullptr;   ///< 班次列表
    QLineEdit *m_nameEditPtr = nullptr;   ///< 班次名称
    QTimeEdit *m_startEditPtr = nullptr;  ///< 上班时间
    QTimeEdit *m_endEditPtr = nullptr;    ///< 下班时间
    QSpinBox *m_graceSpinPtr = nullptr;   ///< 迟到宽限（0-120 分钟）
    QPushButton *m_saveButtonPtr = nullptr;   ///< "保存"
    QPushButton *m_deleteButtonPtr = nullptr; ///< "删除"

    qint64 m_selectedShiftId = -1;   ///< 当前编辑的班次 ID；-1 表示新建
};
