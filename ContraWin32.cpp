/*
 * 复刻版魂斗罗小游戏 —— Win32 GDI 版
 * ------------------------------------------------------------
 * 不依赖 EasyX，不需要任何第三方库。
 * 只需要 Windows SDK（Visual Studio 勾选“使用 C++ 的桌面开发”，
 * 或 Dev-C++ 自带 MinGW）即可编译运行。
 *
 * 窗口：800 x 600
 * 操作：A/D 左右移动，W 跳跃，J 发射子弹，ESC 退出，R 重新开始
 * 结构：PlayerModule（玩家）/ BulletModule（子弹）/ EnemyModule（敌人）
 * 敌人：各自区间来回巡逻 + 随机/感知跳跃 + 重力平台碰撞
 */

#include <windows.h>
#include <algorithm>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <cmath>

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#endif

// ============================================================
// 全局配置与通用工具
// ============================================================
namespace GameConfig
{
    const int   WINDOW_W   = 800;
    const int   WINDOW_H   = 600;
    const int   GROUND_Y   = 520;          // 地面上表面 y 坐标
    const int   FPS        = 60;
    const float STEP       = 1.0f / FPS;   // 固定时间步长

    const float MOVE_SPEED = 250.0f;
    const float JUMP_SPEED = -560.0f;      // y 轴向下为正，所以起跳为负
    const float GRAVITY    = 1500.0f;

    const float BULLET_SPEED = 520.0f;
    const float BULLET_CD    = 0.15f;

    const int   ENEMY_TOTAL       = 12;    // 本关敌人总数，全部消灭即获胜
    const float ENEMY_SPEED       = 55.0f; // 敌人移动放慢，给玩家操作时间
    const float ENEMY_JUMP_SPEED  = -540.0f;
    const float ENEMY_JUMP_MIN    = 1.0f;
    const float ENEMY_JUMP_MAX    = 2.8f;
    const float ENEMY_SENSE_X     = 220.0f;
    const float ENEMY_BULLET_SPEED = 210.0f;
    const float ENEMY_FIRE_MIN    = 2.8f;  // 敌人射击间隔下限（低频）
    const float ENEMY_FIRE_MAX    = 4.5f;
    const float SPAWN_CD          = 1.6f;
}

struct Rect
{
    float x, y, w, h;
};

struct Platform
{
    Rect box;
};

// AABB 矩形碰撞
bool isOverlap(const Rect& a, const Rect& b)
{
    return a.x < b.x + b.w &&
           a.x + a.w > b.x &&
           a.y < b.y + b.h &&
           a.y + a.h > b.y;
}

// 按键状态表：只记录发给本游戏窗口的按键，不再读取全局键盘状态
bool g_keys[256] = {};

// 全局键盘钩子：游戏运行时拦住 A/D/W/J/R/ESC，避免打到别的窗口
HWND  g_gameWnd = nullptr;
HHOOK g_keyHook = nullptr;

bool keyDown(int vk)
{
    return g_keys[vk & 0xFF];
}

// GDI 填充矩形
void fillRect(HDC hdc, int x, int y, int w, int h, COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);
    RECT r = { x, y, x + w, y + h };
    FillRect(hdc, &r, brush);
    DeleteObject(brush);
}

// 地面 + 一块浮空平台
std::vector<Platform> g_platforms =
{
    { { 0,   GameConfig::GROUND_Y, GameConfig::WINDOW_W, GameConfig::WINDOW_H - GameConfig::GROUND_Y } },
    { { 520, 430, 140, 16 } }
};

HFONT g_font = nullptr;

// ============================================================
// 模块一：玩家 PlayerModule
// ============================================================
namespace PlayerModule
{
    struct Player
    {
        Rect  box;
        float vx;
        float vy;
        bool  onGround;
    };

    Player player;

    void reset()
    {
        player.box = { 80, GameConfig::GROUND_Y - 40, 30, 40 };
        player.vx = 0;
        player.vy = 0;
        player.onGround = true;
    }

    void update(float dt, bool& jumpPressedLast)
    {
        // 左右移动 + 屏幕边界限制
        bool left  = keyDown('A');
        bool right = keyDown('D');
        float dir = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);

        player.vx = dir * GameConfig::MOVE_SPEED;
        player.box.x += player.vx * dt;
        if (player.box.x < 0)
            player.box.x = 0;
        if (player.box.x > GameConfig::WINDOW_W - player.box.w)
            player.box.x = GameConfig::WINDOW_W - player.box.w;

        // W 跳跃：只在刚按下且站在地面时生效
        bool jumpPressed = keyDown('W');
        if (jumpPressed && !jumpPressedLast && player.onGround)
        {
            player.vy = GameConfig::JUMP_SPEED;
            player.onGround = false;
        }
        jumpPressedLast = jumpPressed;

        // 重力 + 垂直位移
        float oldY = player.box.y;
        player.vy += GameConfig::GRAVITY * dt;
        player.box.y += player.vy * dt;
        player.onGround = false;

        // 平台碰撞：下落且上一帧底部在平台顶部之上时落地
        for (const auto& plat : g_platforms)
        {
            const Rect& p = plat.box;
            bool horizontalHit = player.box.x < p.x + p.w &&
                                 player.box.x + player.box.w > p.x;
            float prevBottom = oldY + player.box.h;
            float currBottom = player.box.y + player.box.h;

            if (horizontalHit && player.vy >= 0 &&
                prevBottom <= p.y + 6 && currBottom >= p.y)
            {
                player.box.y = p.y - player.box.h;
                player.vy = 0;
                player.onGround = true;
            }
        }

        // 不能跳出屏幕顶部
        if (player.box.y < 0)
        {
            player.box.y = 0;
            if (player.vy < 0) player.vy = 0;
        }

        // 兜底：掉出屏幕底部时拉回
        if (player.box.y > GameConfig::WINDOW_H - player.box.h)
        {
            player.box.y = GameConfig::WINDOW_H - player.box.h;
            player.vy = 0;
            player.onGround = true;
        }
    }

    void draw(HDC hdc)
    {
        fillRect(hdc,
                 (int)player.box.x, (int)player.box.y,
                 (int)player.box.w, (int)player.box.h,
                 RGB(60, 160, 240));

        // 枪口色块
        fillRect(hdc,
                 (int)(player.box.x + player.box.w - 4), (int)(player.box.y + 14),
                 8, 8,
                 RGB(255, 255, 0));
    }
}

// ============================================================
// 模块二：子弹 BulletModule
// ============================================================
namespace BulletModule
{
    struct Bullet
    {
        Rect  box;
        float vx;
        float vy;
        int   side;     // 0 = 玩家子弹，1 = 敌人子弹
        bool  active;
    };

    std::vector<Bullet> bullets;
    float cooldown = 0;

    void reset()
    {
        bullets.clear();
        cooldown = 0;
    }

    // 敌人射击：由 EnemyModule 调用
    void spawnEnemyBullet(float x, float y, float vx, float vy)
    {
        Bullet b;
        b.box = { x, y, 10, 10 };
        b.vx = vx;
        b.vy = vy;
        b.side = 1;
        b.active = true;
        bullets.push_back(b);
    }

    // firing：J 键是否按下
    void update(float dt, const PlayerModule::Player& p, bool firing)
    {
        if (cooldown > 0) cooldown -= dt;

        if (firing && cooldown <= 0)
        {
            Bullet b;
            b.box = { p.box.x + p.box.w - 2,
                      p.box.y + p.box.h / 2 - 3,
                      16, 6 };
            b.vx = GameConfig::BULLET_SPEED;
            b.vy = 0;
            b.side = 0;
            b.active = true;
            bullets.push_back(b);
            cooldown = GameConfig::BULLET_CD;
        }

        for (auto& b : bullets)
        {
            if (!b.active) continue;
            b.box.x += b.vx * dt;
            b.box.y += b.vy * dt;
            if (b.box.x > GameConfig::WINDOW_W || b.box.x < -20 ||
                b.box.y > GameConfig::WINDOW_H || b.box.y < -20)
                b.active = false;
        }

        bullets.erase(
            std::remove_if(bullets.begin(), bullets.end(),
                           [](const Bullet& b) { return !b.active; }),
            bullets.end());
    }

    void draw(HDC hdc)
    {
        for (const auto& b : bullets)
        {
            fillRect(hdc,
                     (int)b.box.x, (int)b.box.y,
                     (int)b.box.w, (int)b.box.h,
                     b.side == 0 ? RGB(255, 255, 0) : RGB(255, 120, 40));
        }
    }
}

// ============================================================
// 模块三：敌人 EnemyModule
// ============================================================
namespace EnemyModule
{
    struct Enemy
    {
        Rect  box;
        float vx;
        float vy;
        bool  onGround;
        float jumpTimer;    // 下一次随机跳跃倒计时
        float fireTimer;    // 下一次射击倒计时（低频）
        float patrolLeft;   // 各自巡逻区间的左边界
        float patrolRight;  // 各自巡逻区间的右边界
        bool  active;
    };

    std::vector<Enemy> enemies;
    float spawnTimer = 0.5f;
    int   spawnedCount = 0;  // 已刷新的敌人总数

    // [lo, hi) 区间随机数：让每个敌人的跳跃节奏和巡逻范围都不同
    float randRange(float lo, float hi)
    {
        return lo + (float)rand() / ((float)RAND_MAX + 1.0f) * (hi - lo);
    }

    void reset()
    {
        enemies.clear();
        spawnTimer = 0.5f;
        spawnedCount = 0;
        srand((unsigned int)GetTickCount());
    }

    void update(float dt, const Rect& playerBox)
    {
        // 从屏幕右侧定时刷新
        spawnTimer -= dt;
        if (spawnTimer <= 0 && spawnedCount < GameConfig::ENEMY_TOTAL)
        {
            Enemy e;
            e.box = { (float)(GameConfig::WINDOW_W - 40),
                      (float)(GameConfig::GROUND_Y - 34),
                      34, 34 };
            e.vx = -GameConfig::ENEMY_SPEED;
            e.vy = 0;
            e.onGround = true;
            e.jumpTimer = randRange(0.4f, 1.8f);
            e.fireTimer = randRange(GameConfig::ENEMY_FIRE_MIN,
                                    GameConfig::ENEMY_FIRE_MAX);
            e.patrolLeft  = randRange(0.0f, 140.0f);
            e.patrolRight = randRange(660.0f, (float)GameConfig::WINDOW_W);
            e.active = true;
            enemies.push_back(e);
            spawnedCount++;
            spawnTimer = GameConfig::SPAWN_CD;
        }

        float playerCx = playerBox.x + playerBox.w * 0.5f;
        float playerBottom = playerBox.y + playerBox.h;

        for (auto& e : enemies)
        {
            if (!e.active) continue;

            // 1) 区间巡逻：走到自己的边界就掉头，每个敌人的范围不同
            e.box.x += e.vx * dt;
            if (e.box.x <= e.patrolLeft)
            {
                e.box.x = e.patrolLeft;
                e.vx = GameConfig::ENEMY_SPEED;
            }
            if (e.box.x + e.box.w >= e.patrolRight)
            {
                e.box.x = e.patrolRight - e.box.w;
                e.vx = -GameConfig::ENEMY_SPEED;
            }

            // 2) 跳跃决策：倒计时随机跳；玩家在附近且站得更高时立刻追跳
            e.jumpTimer -= dt;
            float enemyCx = e.box.x + e.box.w * 0.5f;
            float dx = enemyCx > playerCx ? enemyCx - playerCx : playerCx - enemyCx;
            bool playerNear = dx < GameConfig::ENEMY_SENSE_X;
            bool playerAbove = playerBottom < e.box.y + e.box.h - 8.0f;
            if (e.onGround && (e.jumpTimer <= 0.0f || (playerNear && playerAbove)))
            {
                e.vy = GameConfig::ENEMY_JUMP_SPEED * randRange(0.9f, 1.1f);
                e.onGround = false;
                e.jumpTimer = randRange(GameConfig::ENEMY_JUMP_MIN,
                                        GameConfig::ENEMY_JUMP_MAX);
            }

            // 3) 低频射击：朝玩家当前位置发射一颗子弹
            e.fireTimer -= dt;
            if (e.fireTimer <= 0.0f)
            {
                float ex = e.box.x + e.box.w * 0.5f;
                float ey = e.box.y + e.box.h * 0.5f;
                float dx = playerCx - ex;
                float dy = (playerBox.y + playerBox.h * 0.5f) - ey;
                float len = sqrtf(dx * dx + dy * dy);
                if (len < 1.0f) len = 1.0f;

                BulletModule::spawnEnemyBullet(
                    ex - 5.0f, ey - 5.0f,
                    dx / len * GameConfig::ENEMY_BULLET_SPEED,
                    dy / len * GameConfig::ENEMY_BULLET_SPEED);

                e.fireTimer = randRange(GameConfig::ENEMY_FIRE_MIN,
                                        GameConfig::ENEMY_FIRE_MAX);
            }

            // 4) 重力 + 平台碰撞：跳起后能落回地面或浮空平台
            float oldY = e.box.y;
            e.vy += GameConfig::GRAVITY * dt;
            e.box.y += e.vy * dt;
            e.onGround = false;

            for (const auto& plat : g_platforms)
            {
                const Rect& p = plat.box;
                bool horizontalHit = e.box.x < p.x + p.w &&
                                     e.box.x + e.box.w > p.x;
                float prevBottom = oldY + e.box.h;
                float currBottom = e.box.y + e.box.h;

                if (horizontalHit && e.vy >= 0 &&
                    prevBottom <= p.y + 6 && currBottom >= p.y)
                {
                    e.box.y = p.y - e.box.h;
                    e.vy = 0;
                    e.onGround = true;
                }
            }

            // 边界兜底
            if (e.box.y < 0)
            {
                e.box.y = 0;
                if (e.vy < 0) e.vy = 0;
            }
            if (e.box.y > GameConfig::WINDOW_H - e.box.h)
            {
                e.box.y = GameConfig::WINDOW_H - e.box.h;
                e.vy = 0;
                e.onGround = true;
            }
        }
    }

    void draw(HDC hdc)
    {
        for (const auto& e : enemies)
        {
            if (!e.active) continue;

            // 空中橙色、地面红色，跳跃状态一眼可见
            fillRect(hdc,
                     (int)e.box.x, (int)e.box.y,
                     (int)e.box.w, (int)e.box.h,
                     e.onGround ? RGB(230, 70, 70) : RGB(255, 150, 50));

            // 眼睛朝向移动方向
            int eyeX = e.vx < 0 ? (int)e.box.x + 5
                                : (int)(e.box.x + e.box.w - 11);
            fillRect(hdc, eyeX, (int)e.box.y + 7, 6, 6,
                     RGB(255, 240, 190));
        }
    }
}

// ============================================================
// 绘制整帧
// ============================================================
void drawScene(HDC hdc, int score, bool gameOver, bool victory)
{
    fillRect(hdc, 0, 0, GameConfig::WINDOW_W, GameConfig::WINDOW_H,
             RGB(25, 30, 55));

    // 平台
    for (const auto& plat : g_platforms)
    {
        const Rect& p = plat.box;
        fillRect(hdc, (int)p.x, (int)p.y, (int)p.w, (int)p.h,
                 RGB(90, 100, 120));
    }

    PlayerModule::draw(hdc);
    BulletModule::draw(hdc);
    EnemyModule::draw(hdc);

    // HUD
    HFONT oldFont = (HFONT)SelectObject(hdc, g_font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));

    char buf[64];
    wsprintfA(buf, "SCORE: %d   KILLS: %d/%d", score,
              EnemyModule::spawnedCount - (int)EnemyModule::enemies.size(),
              GameConfig::ENEMY_TOTAL);
    TextOutA(hdc, 12, 10, buf, (int)strlen(buf));
    TextOutA(hdc, 12, 34, "A/D Move   W Jump   J Shoot   ESC Quit", 39);

    if (gameOver || victory)
    {
        fillRect(hdc, 180, 220, 440, 160, RGB(15, 15, 25));
        if (victory)
        {
            SetTextColor(hdc, RGB(120, 255, 140));
            TextOutA(hdc, 300, 260, "YOU WIN!", 8);
        }
        else
        {
            SetTextColor(hdc, RGB(255, 90, 90));
            TextOutA(hdc, 275, 260, "GAME OVER", 9);
        }
        SetTextColor(hdc, RGB(255, 255, 255));
        TextOutA(hdc, 285, 325, "Press R to restart", 18);
    }

    SelectObject(hdc, oldFont);
}

// 强制抢到前台和键盘焦点（绕过 Windows 的后台进程焦点限制）
void forceForeground(HWND hwnd)
{
    HWND fg = GetForegroundWindow();
    DWORD fgTid = GetWindowThreadProcessId(fg, nullptr);
    DWORD curTid = GetCurrentThreadId();

    bool attached = false;
    if (fgTid && fgTid != curTid)
        attached = (AttachThreadInput(curTid, fgTid, TRUE) != 0);

    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    SetActiveWindow(hwnd);
    SetFocus(hwnd);

    if (attached)
        AttachThreadInput(curTid, fgTid, FALSE);
}

// 低级键盘钩子：拦下游戏按键，转发给游戏窗口，并阻止它们进入其它程序
LRESULT CALLBACK KeyboardHook(int nCode, WPARAM wp, LPARAM lp)
{
    if (nCode >= 0 && g_gameWnd)
    {
        KBDLLHOOKSTRUCT* key = reinterpret_cast<KBDLLHOOKSTRUCT*>(lp);
        DWORD vk = key->vkCode;

        bool isGameKey = (vk == 'A' || vk == 'D' || vk == 'W' ||
                          vk == 'J' || vk == 'R' || vk == VK_ESCAPE);

        if (isGameKey)
        {
            bool down = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
            bool up   = (wp == WM_KEYUP   || wp == WM_SYSKEYUP);

            if (down && GetForegroundWindow() != g_gameWnd)
                forceForeground(g_gameWnd);

            if (down || up)
            {
                PostMessageA(g_gameWnd,
                             down ? WM_KEYDOWN : WM_KEYUP,
                             vk, 0);
                return 1;   // 吃掉按键，不再传给桌面或其它窗口
            }
        }
    }

    return CallNextHookEx(g_keyHook, nCode, wp, lp);
}

// ============================================================
// 窗口过程
// ============================================================
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_KEYDOWN:
        g_keys[wp & 0xFF] = true;
        return 0;   // 吃掉按键，不让系统转成字符发给别处

    case WM_KEYUP:
        g_keys[wp & 0xFF] = false;
        return 0;

    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ACTIVATE:
        // 切换焦点时清空按键，避免人物一直走/一直跳
        memset(g_keys, 0, sizeof(g_keys));
        return 0;

    case WM_LBUTTONDOWN:
        // 点击游戏窗口即抢回键盘焦点
        forceForeground(hwnd);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ============================================================
// 主逻辑：固定步长更新 + 限帧绘制
// ============================================================
int gameMain(HINSTANCE hInst, int nCmdShow)
{
    const char* CLASS_NAME = "ContraWin32Class";

    WNDCLASSEXA wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = CLASS_NAME;

    if (!RegisterClassExA(&wc)) return 1;

    RECT rc = { 0, 0, GameConfig::WINDOW_W, GameConfig::WINDOW_H };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND hwnd = CreateWindowExA(0, CLASS_NAME, "Contra - Win32 GDI",
                                style, x, y, w, h,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 2;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    // 启动后立刻抢到前台和键盘焦点，避免按键跑到别的窗口
    forceForeground(hwnd);

    // 安装低级键盘钩子：游戏键只进游戏，不进桌面/聊天框
    g_gameWnd = hwnd;
    g_keyHook = SetWindowsHookExA(WH_KEYBOARD_LL, KeyboardHook, hInst, 0);

    // 双缓冲画布
    HDC screenDC = GetDC(hwnd);
    HDC memDC    = CreateCompatibleDC(screenDC);
    HBITMAP bmp  = CreateCompatibleBitmap(screenDC,
                                          GameConfig::WINDOW_W,
                                          GameConfig::WINDOW_H);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);
    ReleaseDC(hwnd, screenDC);

    // 文本字体
    g_font = CreateFontA(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                         ANSI_CHARSET, OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                         DEFAULT_PITCH, "Consolas");

    PlayerModule::reset();
    BulletModule::reset();
    EnemyModule::reset();

    bool gameOver = false;
    bool victory = false;
    bool jumpPressedLast = false;
    int score = 0;

    DWORD lastTime = GetTickCount();
    float accumulator = 0.0f;
    bool running = true;

    while (running)
    {
        DWORD now = GetTickCount();
        accumulator += (now - lastTime) / 1000.0f;
        lastTime = now;
        if (accumulator > 0.25f) accumulator = 0.25f;  // 防止卡顿后追帧过多

        MSG msg;
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                running = false;
                break;
            }
            // 不调用 TranslateMessage：游戏不需要字符消息，避免按键被转成文本
            DispatchMessageA(&msg);
        }
        if (!running) break;

        // ESC 退出
        if (keyDown(VK_ESCAPE))
        {
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
            continue;
        }

        while (accumulator >= GameConfig::STEP)
        {
            accumulator -= GameConfig::STEP;

            if (!gameOver && !victory)
            {
                PlayerModule::update(GameConfig::STEP, jumpPressedLast);
                BulletModule::update(GameConfig::STEP,
                                     PlayerModule::player,
                                     keyDown('J'));
                EnemyModule::update(GameConfig::STEP, PlayerModule::player.box);

                // 子弹击中敌人：敌人和子弹都消失
                for (auto& b : BulletModule::bullets)
                {
                    if (!b.active || b.side != 0) continue;  // 只有玩家子弹能打敌人
                    for (auto& e : EnemyModule::enemies)
                    {
                        if (e.active && isOverlap(b.box, e.box))
                        {
                            e.active = false;
                            b.active = false;
                            score += 100;
                            break;
                        }
                    }
                }

                EnemyModule::enemies.erase(
                    std::remove_if(EnemyModule::enemies.begin(),
                                   EnemyModule::enemies.end(),
                                   [](const EnemyModule::Enemy& e) { return !e.active; }),
                    EnemyModule::enemies.end());

                // 玩家碰到敌人，或被敌人子弹击中：游戏结束
                for (const auto& e : EnemyModule::enemies)
                {
                    if (isOverlap(PlayerModule::player.box, e.box))
                    {
                        gameOver = true;
                        break;
                    }
                }
                if (!gameOver)
                {
                    for (const auto& b : BulletModule::bullets)
                    {
                        if (b.active && b.side == 1 &&
                            isOverlap(PlayerModule::player.box, b.box))
                        {
                            gameOver = true;
                            break;
                        }
                    }
                }

                // 胜利条件：刷完全部敌人并全部消灭
                if (!gameOver &&
                    EnemyModule::spawnedCount >= GameConfig::ENEMY_TOTAL &&
                    EnemyModule::enemies.empty())
                {
                    victory = true;
                }
            }
            else if (keyDown('R'))
            {
                // 游戏结束后按 R 重开
                PlayerModule::reset();
                BulletModule::reset();
                EnemyModule::reset();
                score = 0;
                jumpPressedLast = false;
                gameOver = false;
                victory = false;
            }
        }

        // 画到内存 DC，再一次性拷到窗口
        drawScene(memDC, score, gameOver, victory);
        HDC dc = GetDC(hwnd);
        BitBlt(dc, 0, 0, GameConfig::WINDOW_W, GameConfig::WINDOW_H,
               memDC, 0, 0, SRCCOPY);
        ReleaseDC(hwnd, dc);

        // 限制到约 60 FPS
        DWORD cost = GetTickCount() - now;
        if (cost < 1000 / GameConfig::FPS)
            Sleep(1000 / GameConfig::FPS - cost);
    }

    // 清理
    if (g_keyHook)
    {
        UnhookWindowsHookEx(g_keyHook);
        g_keyHook = nullptr;
    }
    g_gameWnd = nullptr;

    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    DeleteObject(g_font);
    UnregisterClassA(CLASS_NAME, hInst);

    return 0;
}

// ============================================================
// 多入口兼容：控制台 / Windows 子系统，ANSI / Unicode 都能编译
// ============================================================
int main()
{
    return gameMain(GetModuleHandleA(nullptr), SW_SHOW);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow)
{
    return gameMain(hInst, nCmdShow);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow)
{
    return gameMain(hInst, nCmdShow);
}
