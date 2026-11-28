/**
 * @file AttendanceDialog.h
 * @brief 考勤记录查询与导出
 *
 * 阅读提示：选择日期范围 → 按"人+日期"聚合出上下班时间与状态 → 表格展示；
 * "导出 CSV"直接复用 AttendanceDatabase::ExportCsv，格式与表格一致。
 *
 * 界面由 AttendanceDialog.ui 定义，控件通过 m_uiPtr->控件名 访问。
 */

#pragma once

#include <QDialog>

class AttendanceDatabase;

namespace Ui
{
class AttendanceDialog;
}

/**
 * @brief 考勤记录对话框
 */
class AttendanceDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief 构造：搭界面并立即查询当天数据
     */
    explicit AttendanceDialog(AttendanceDatabase *databasePtr, QWidget *parentPtr = nullptr);

    ~AttendanceDialog() override;

private:
    /** @brief 表格列头、日期初值、样式与信号连接（控件由 setupUi 创建） */
    void InitUi();

    /**
     * @brief 按当前日期范围查询并填表
     *
     * 状态列：正常=绿色，其余（迟到/早退/缺卡等）=橙色。
     */
    void RefreshTable();

    /** @brief 槽：刷新 */
    void Click_refreshButton();

    /**
     * @brief 槽：导出 CSV
     *
     * 默认目录优先 /media/pi（插 U 盘时直接导出），否则用户主目录。
     * 默认文件名 attendance_起_止.csv。
     */
    void Click_exportButton();

    AttendanceDatabase *m_databasePtr = nullptr; ///< 考勤库（不拥有）
    Ui::AttendanceDialog *m_uiPtr = nullptr;     ///< .ui 控件入口；析构时 delete
};