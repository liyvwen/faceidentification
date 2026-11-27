/**
 * @file AttendanceDialog.h
 * @brief 考勤记录查询与导出
 *
 * 阅读提示：选择日期范围 → 按"人+日期"聚合出上下班时间与状态 → 表格展示；
 * "导出 CSV"直接复用 AttendanceDatabase::ExportCsv，格式与表格一致。
 */

#pragma once

#include <QDialog>

class AttendanceDatabase;
class QDateEdit;
class QLabel;
class QTableWidget;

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

private:
    /** @brief 搭建界面：日期范围 + 表格 + 汇总 + 关闭 */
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
    QDateEdit *m_fromDateEditPtr = nullptr;      ///< 起始日期
    QDateEdit *m_toDateEditPtr = nullptr;        ///< 结束日期
    QTableWidget *m_tablePtr = nullptr;          ///< 结果表格
    QLabel *m_summaryLabelPtr = nullptr;         ///< "共 N 条记录"
};
