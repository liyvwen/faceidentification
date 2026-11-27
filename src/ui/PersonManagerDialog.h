/**
 * @file PersonManagerDialog.h
 * @brief 人员管理：列表、搜索、编辑、停用/恢复、名单导入导出、班次入口
 *
 * 阅读提示：这是"人事后台"，不参与识别。它提供：
 * - 人员列表（含样本数/状态/班次）；
 * - 编辑基础信息、停用/恢复、清空人脸；
 * - 名单 CSV 导入/导出；
 * - 班次管理入口（打开 ShiftDialog）。
 *
 * 与"批量录入"的分工：
 *   人员管理 = 先建名单/改资料；批量录入 = 给名单里的人采脸。
 */

#pragma once

#include <QDialog>
#include <QHash>
#include <QVector>

#include "db/AttendanceDatabase.h"
#include "db/FaceDatabase.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

/**
 * @brief 人员管理对话框
 */
class PersonManagerDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief 构造
     * @param faceDatabasePtr 人脸库（人员/特征）
     * @param attendanceDatabasePtr 考勤库（班次名）；可为空
     */
    PersonManagerDialog(FaceDatabase *faceDatabasePtr,
                        AttendanceDatabase *attendanceDatabasePtr,
                        QWidget *parentPtr = nullptr);

private:
    /** @brief 搭建界面：搜索 + 显示已停用 + 表格 + 操作按钮 */
    void InitUi();

    /**
     * @brief 刷新人员表格
     *
     * 搜索不重新查库，只是隐藏不匹配的行，避免输入时频繁 IO。
     */
    void RefreshTable();

    /** @brief 从考勤库读取班次 ID→名称的映射 */
    void RefreshShiftNames();

    /** @brief 刷新底部统计（总人数/停用数/未录入数） */
    void UpdateSummary();

    /** @brief 刷新按钮：保留接口，实际刷新由 RefreshTable 完成 */
    void Click_refreshButton();

    /** @brief 编辑选中人员（打开 PersonEditDialog，工号查重后写库） */
    void Click_editButton();

    /** @brief 停用/恢复选中人员（停用前二次确认） */
    void Click_toggleActiveButton();

    /** @brief 清空选中人员的人脸特征（二次确认） */
    void Click_clearFeaturesButton();

    /** @brief 打开班次管理窗口，关闭后刷新表格里的班次名 */
    void Click_shiftButton();

    /**
     * @brief 导入名单 CSV
     *
     * 格式：工号,姓名,部门（UTF-8，可带表头）。
     * 已存在的工号跳过；空行/字段不足/工号或姓名为空算无效行。
     * 导入后只建人员、不采脸，需要到"批量录入"补录。
     */
    void Click_importButton();

    /**
     * @brief 导出名单 CSV（UTF-8 BOM）
     *
     * 包含工号、姓名、部门、班次、样本数、状态、注册时间。
     */
    void Click_exportButton();

    /**
     * @brief 当前选中的人员记录
     * @return 未选中返回 nullptr
     *
     * 通过表格第 0 列 UserRole 里的 personId 在 m_records 中查找。
     */
    const PersonRecord *SelectedRecord() const;

    FaceDatabase *m_faceDatabasePtr = nullptr;          ///< 人脸库（不拥有）
    AttendanceDatabase *m_attendanceDatabasePtr = nullptr; ///< 考勤库（取班次名）

    QLineEdit *m_searchEditPtr = nullptr;      ///< 搜索框
    QCheckBox *m_showInactivePtr = nullptr;    ///< 是否显示已停用
    QLabel *m_summaryLabelPtr = nullptr;       ///< 统计文字
    QTableWidget *m_tablePtr = nullptr;        ///< 人员表格
    QPushButton *m_toggleActiveButtonPtr = nullptr; ///< "停用/恢复"按钮（文字随选中状态变化）

    QVector<PersonRecord> m_records;           ///< 最近一次读出的全部人员
    QHash<qint64, QString> m_shiftNames;       ///< 班次 ID → 名称
};
