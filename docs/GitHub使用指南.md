# GitHub 项目创建与代码提交指南

> 适用项目：`faceidentification`（本地仓库 `d:\product\faceidentification`，远端 `github.com/liyvwen/faceidentification`，分支 `main`）
> 命令在 **Git Bash** 中执行（Windows 开始菜单搜索 Git Bash）。

---

## 0. 先理解四个地方

| 名称     | 说明                                                                   |
| -------- | ---------------------------------------------------------------------- |
| 工作区   | 你正在编辑的文件（`d:\product\faceidentification`）                  |
| 暂存区   | 执行 `git add` 后，文件进入"待提交清单"                              |
| 本地仓库 | 执行 `git commit` 后，改动成为一个**版本**（历史记录存在本机） |
| 远端仓库 | 执行 `git push` 后，版本才真正上传到 GitHub                          |

一句话记：**add 是装车，commit 是存档，push 是发货**。只 add 不 commit，GitHub 上什么都不会变。

---

## 1. 在 GitHub 创建仓库并上传现有代码

### 1.1 网页创建空仓库

1. 登录 GitHub → 右上角 `+` → **New repository**；
2. 填写 Repository name（例如 `faceidentification`）；
3. 选择 Public / Private；
4. **不要勾选** "Add a README file" / "Add .gitignore" / "Choose a license"（本地已有代码时，勾选会导致首次推送出现无关的历史冲突）；
5. 点击 Create repository，复制页面上给出的仓库地址（形如 `https://github.com/用户名/仓库名.git`）。

### 1.2 本地已有代码，首次上传

```bash
cd /d/product/faceidentification

git init                       # 把当前目录变成 Git 仓库（已经 init 过会提示 reinitialized，可忽略）
git add .                      # 把文件放进暂存区（先确认 .gitignore 已排除模型/数据库/构建目录）
git commit -m "初始提交：树莓派人脸识别考勤系统"   # 生成第一个版本
git branch -M main             # 主分支命名为 main（GitHub 默认）

git remote add origin https://github.com/<用户名>/<仓库名>.git
git push -u origin main        # -u 记住上游，之后直接 git push 即可
```

首次推送需要认证，见第 6 节。

### 1.3 在新电脑上获取代码

```bash
git clone https://github.com/<用户名>/<仓库名>.git
```

> 本项目已经完成 1.2 / 1.3（远端是 `origin`，分支 `main`），日常开发只需要第 2、3 节的流程。

---

## 2. 修改已有文件后，如何提交

完整流程只有五步：

```bash
cd /d/product/faceidentification

# 1) 看看改了什么
git status                  # 文件清单（红=未暂存，绿=已暂存，??=未跟踪）
git diff                    # 具体改了哪些行
git diff --stat             # 只看文件清单和增删行数

# 2) 把要提交的文件放进暂存区（按文件/目录精确添加，不建议无脑 git add -A）
git add src/ui/PersonEditDialog.h src/ui/PersonEditDialog.cpp

# 3) 生成一个版本（提交说明写法见第 4 节）
cat > commit_msg.txt <<'EOF'
【说明】
1、修改 PersonEditDialog 的班次下拉初始化顺序
2、修复姓名清空时确定按钮未校验的问题
EOF
git commit -F commit_msg.txt
rm commit_msg.txt

# 4) 上传到 GitHub
git push origin main
```

### 2.1 `git status` 两列怎么看

```text
M  src/ui/EnrollDialog.cpp     # 左列有 M：已暂存，等待提交
 M src/ui/EnrollDialog.cpp     # 右列有 M：只在工作区改了，还没 add
A  src/ui/NewDialog.ui         # 新文件已暂存
?? commit_msg.txt              # 未跟踪（新文件，还没 add）
```

> 只有**左列非空**的内容才会进入下一次 commit。

### 2.2 只改了部分文件

```bash
git add src/ui/EnrollDialog.cpp      # 只暂存这一个
git commit -m "【说明】..."           # 单行说明可用 -m
```

### 2.3 提交完发现说明写错了（尚未 push）

```bash
git commit --amend -F commit_msg.txt
```

---

## 3. 新增文件后，如何提交

新增文件在 `git status` 中显示为 `??`，需要先 `git add`：

```bash
cd /d/product/faceidentification

git status                          # 新文件会出现在 ?? 一栏

git add src/ui/NewDialog.ui src/ui/NewDialog.h src/ui/NewDialog.cpp
# 新增整个目录：
# git add src/newmodule/

git commit -F commit_msg.txt
git push origin main
```

### 3.1 为什么有些新文件看不到

被 `.gitignore` 排除的文件不会出现在 `??` 里。本项目已排除：

```text
build/           构建目录
models/*.onnx    模型文件（3–40 MB，不进仓库）
*.db / *.db-wal  人脸库/考勤库运行数据
logs/            运行日志
export/          导出的 CSV
```

查看被忽略的文件：`git status --ignored`。

### 3.2 新增文件时的注意事项

- 模型、数据库、日志、编译产物**不要**提交；
- 不要提交含密码、Token 的文件；
- 二进制大文件如果确实必须进仓库，应改用 Git LFS（本次不展开）；
- `.ui`、`.h`、`.cpp` 这类源码文件正常提交即可。

---

## 4. 提交说明（commit message）怎么写

本项目已有提交是中文风格，统一使用下面的格式：

```text
【说明】
1、动词 + 对象 + 简短描述
2、动词 + 对象 + 简短描述
3、动词 + 对象 + 简短描述
```

规则：

- 第一行固定写 **`【说明】`**（全角方括号），不要写成 "Changelog"、"修改说明" 等；
- 条目用 `1、2、3、`（半角数字 + 全角顿号）；
- **每条以动词开头**：新增 / 增加 / 修改 / 修复 / 优化 / 完善 / 调整 / 删除 / 规范 / 补充；
- **每条只占一行**，内容长就精简措辞，不换行；
- 默认 **3–5 条**，只写"做了什么"，不写"为什么"，不写"完美、大幅提升"这类主观评价；
- 类名、文件名、配置项等保留英文原文。

### 4.1 示例：修改已有功能

```text
【说明】
1、修改六个人机界面为 .ui 文件，控件统一通过 m_uiPtr 访问
2、修复删除人员后表格仍保留旧选中行的问题
3、调整考勤日报状态列颜色，正常为绿色、异常为橙色
```

### 4.2 示例：新增功能

```text
【说明】
1、新增班次管理界面，支持班次的新增、修改、删除
2、新增人员停用/恢复功能，停用后不参与识别且保留考勤记录
3、增加名单 CSV 导入导出（工号/姓名/部门/班次/样本数）
```

### 4.3 示例：修复问题

```text
【说明】
1、修复活体检测输入未使用 0-255 像素导致分类结果恒定的问题
2、修复人脸检测结果按 x1y1x2y2 解析导致的负宽度问题
```

> 如果以后参与英文项目，则改用 Conventional Commits：`feat: add ...` / `fix: ...`，一行祈使句，首字母小写。

---

## 5. 如何查看提交的版本

### 5.1 本地查看

```bash
git log --oneline                 # 每次提交一行：哈希 + 说明首行
git log --oneline -5              # 最近 5 条
git log --oneline --graph --all   # 图形化查看分支与合并
git show <哈希>                    # 某次提交的完整改动（文件 + 具体行）
git show --stat <哈希>             # 某次提交改了哪些文件、增删多少行
git diff HEAD~1 --stat            # 最近一次提交相对上一次的文件清单
git diff <哈希1> <哈希2> -- src/   # 两个版本之间 src 目录的差异
git log -- src/ui/PersonEditDialog.cpp    # 某个文件的修改历史
git blame src/ui/PersonEditDialog.cpp     # 每一行是哪个提交改的
git status                        # 当前有没有未提交的改动
```

### 5.2 在 GitHub 网页查看

仓库首页 → **Commits**（或右侧 "N commits"）→ 点进某次提交可以看到逐文件 diff；也可以按文件查看历史（文件页右上角 **History**）。

### 5.3 用标签标记版本（可选）

```bash
git tag -a v1.0 -m "验收版本"
git push origin v1.0
git tag                    # 查看已有标签
```

适合给交付版本（如 `v1.0`、`v1.1`）打标记，之后可以 `git checkout v1.0` 回到该版本。

---

## 6. 首次推送的认证

远端是 HTTPS 地址时，GitHub 已不接受账号密码，二选一：

### 方式 A：个人访问令牌（PAT）

1. GitHub → Settings → Developer settings → **Personal access tokens** → Tokens (classic) → Generate new token；
2. 勾选 `repo` 权限，生成后复制；
3. 推送时：用户名填 GitHub 用户名，**密码填这个 Token**；
4. Windows 的 Git Credential Manager 会缓存，后续不用重复输入。

### 方式 B：SSH（长期推荐）

```bash
ssh-keygen -t ed25519 -C "你的邮箱"
cat ~/.ssh/id_ed25519.pub        # 复制内容到 GitHub → Settings → SSH and GPG keys

git remote set-url origin git@github.com:<用户名>/<仓库名>.git
git push origin main
```

---

## 7. 常见问题

| 现象                                         | 原因                                                      | 处理                                                                 |
| -------------------------------------------- | --------------------------------------------------------- | -------------------------------------------------------------------- |
| `Everything up-to-date`                    | 只做了 `git add`，没有 `git commit`，本地没产生新版本 | 先 `git commit`，再 `git push`；用 `git log --oneline -3` 确认 |
| 满屏 `LF will be replaced by CRLF`         | Windows 下 `core.autocrlf=true` 的正常提示              | 无害，不影响提交内容，忽略即可                                       |
| 某个文件一直显示 `M`，但 `git diff` 为空 | 文件在共享目录/同步工具中，时间戳被反复刷新               | 内容其实没变；`git add` 该文件刷新缓存即可，或直接忽略             |
| `push rejected (fetch first)`              | 远端有别人/别处的新提交                                   | `git pull --rebase origin main` 后再 `git push`                  |
| 推送 403 / 认证失败                          | 用了账号密码而不是 Token                                  | 改用 PAT 或 SSH                                                      |
| 提交后发现说明写错                           | 尚未 push                                                 | `git commit --amend -F commit_msg.txt`                             |
| 撤销最近一次提交（保留改动）                 | 尚未 push                                                 | `git reset --soft HEAD~1`                                          |
| 撤销暂存（还没 commit）                      | —                                                        | `git restore --staged <文件>`                                      |
| 丢弃未提交的修改                             | —                                                        | `git restore <文件>`（**不可恢复，谨慎**）                   |

---

## 8. 提交前检查清单

- [ ] `git status`：没有不该提交的文件（模型、数据库、日志、临时文件）
- [ ] `git diff --stat`：改动范围符合预期
- [ ] 提交说明符合第 4 节格式（【说明】+ 3–5 条动词开头）
- [ ] `git push` 成功后，`git log --oneline -3` 与 GitHub 网页都能看到新版本
