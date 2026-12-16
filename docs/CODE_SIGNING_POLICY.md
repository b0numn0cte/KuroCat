# Code signing policy

**English** · [简体中文](#代码签名政策)

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

## What is signed

- `KuroCat-Windows-x64.exe` (and the same executable inside `KuroCat-Windows-x64.zip`) published on [GitHub Releases](https://github.com/chanke17/KuroCat/releases).
- Every signed binary is built by the [`build.yml`](../.github/workflows/build.yml) GitHub Actions workflow from the tagged source in this repository. Binaries built anywhere else are never signed.
- The Windows release does not bundle third-party executable or DLL files. Its only external dependencies are Windows system libraries.

Releases published before signing was enabled are unsigned. Their SHA-256 digests are listed on each release page.

## Team roles

| Role | Members |
| :--- | :--- |
| Committers and reviewers | [chanke17](https://github.com/chanke17) (repository owner) |
| Approvers | [chanke17](https://github.com/chanke17) |

- Only committers can push to this repository. Every pull request from other contributors is reviewed by a committer before it is merged.
- Every signing request is approved manually by an approver.
- All team members use multi-factor authentication for GitHub and SignPath.

## Privacy policy

KuroCat reads keyboard, mouse and gamepad input only to animate the desktop cat. Input is processed in memory on your computer:

- Key contents are never recorded, logged or transmitted.
- Settings and simple counters (for example today's keystroke count and the number of petting sessions) are stored locally on your computer only.

KuroCat makes these network requests:

1. **Update check**: shortly after launch (unless the "Check for Updates" setting is switched off), and whenever you choose "Check for Updates" yourself, KuroCat makes one request for the latest release of its own repository to the GitHub API (`api.github.com`). The request carries a user agent with the KuroCat version and nothing else; it contains no personal data beyond what every HTTP request carries (your IP address). When a proxy is entered in the Settings, this request goes through that proxy instead.
2. **No update download**: KuroCat never downloads or installs an update. A newer release is opened on its GitHub page in your browser; the new file is downloaded from there and started by you.
3. **Links you open**: menu items such as the Skin Workshop or the website open in your default browser.

This program will not transfer any other information to other networked systems unless specifically requested by the user or the person installing or operating it. GitHub's handling of these requests is covered by the [GitHub Privacy Statement](https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement).

---

# 代码签名政策

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).（由 SignPath.io 免费提供代码签名，证书由 SignPath Foundation 颁发。）

## 签名范围

- [GitHub Releases](https://github.com/chanke17/KuroCat/releases) 上发布的 `KuroCat-Windows-x64.exe`，以及 `KuroCat-Windows-x64.zip` 里的同一个程序。
- 所有签名的程序都由本仓库的 [`build.yml`](../.github/workflows/build.yml) 工作流从打了 tag 的源码自动编译，其他途径编译的程序一律不签名。
- Windows 发布物不捆绑第三方可执行文件或 DLL 文件，只依赖 Windows 系统库。

启用签名之前发布的版本没有签名，可以用各版本发布页上列出的 SHA-256 校验。

## 团队角色

| 角色 | 成员 |
| :--- | :--- |
| 提交者与审核者 | [chanke17](https://github.com/chanke17)（仓库所有者） |
| 签名审批者 | [chanke17](https://github.com/chanke17) |

- 只有提交者能直接推送到本仓库，其他贡献者的 Pull Request 都要经过提交者审核才会合并。
- 每次签名请求都由审批者手动批准。
- 所有团队成员的 GitHub 和 SignPath 账号都开启了多重身份验证。

## 隐私政策

KuroCat 读取键盘、鼠标和手柄输入，只用来驱动桌面小猫的动画，所有输入都在本机内存里处理：

- 不记录、不保存、不上传任何按键内容。
- 设置项和简单计数（比如今日击键数、摸猫次数）只保存在你的电脑上。

KuroCat 只会发出以下网络请求：

1. **检查更新**：启动后不久（若「检查更新」开关未关闭），以及你手动选择「检查更新…」时，向 GitHub API（`api.github.com`）发出一次请求，获取本仓库的最新发布信息。该请求只带有包含 KuroCat 版本号的 User-Agent，除此之外不包含任何个人数据（只有所有 HTTP 请求都会带的信息，例如 IP 地址）。如果在设置中填写了更新代理，该请求会经过该代理。
2. **不下载更新**：KuroCat 不会下载或安装任何更新。发现新版本时，只是在浏览器中打开该发布的 GitHub 页面，新文件由你从那里下载并运行。
3. **你打开的链接**：皮肤工坊、官网等菜单项会在默认浏览器中打开。

除非用户或安装、运行本程序的人明确要求，本程序不会向其他联网系统传输任何其他信息。GitHub 对上述请求的处理适用 [GitHub 隐私声明](https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement)。
