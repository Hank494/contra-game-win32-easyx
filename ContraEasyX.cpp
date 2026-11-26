/*
 * EasyX 复刻版魂斗罗小游戏（单文件版）
 * ------------------------------------------------------------
 * 目标平台：Windows + EasyX 图形库
 * 编译器：Visual Studio / Dev-C++（均需先安装 EasyX）
 * 窗口尺寸：800 x 600
 * 操作：A/D 左右移动，W 跳跃，J 发射子弹，ESC 退出，R 重新开始
 * 结构：玩家模块 PlayerModule / 子弹模块 BulletModule / 敌人模块 EnemyModule
 * 敌人：各自区间来回巡逻 + 随机/感知跳跃 + 重力平台碰撞
 */

#include <windows.h>
#include <graphics.h>   // EasyX 图形库
#include <tchar.h>
#include <algorithm>
#include <vector>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>

// ============================================================
// 全局常量与通用工具
// ============================================================
namespace GameConfig
{
    const int   WINDOW_W   = 800;
    const int   WINDOW_H   = 600;
    const int   GROUND_Y   = 520;          // 地面上表面 y 坐标
    const int   FPS        = 60;
    const float STEP       = 1.0f / FPS;   // 固定时间步长，保证帧率稳定

    const float MOVE_SPEED = 250.0f;       // 玩家水平速度
    const float JUMP_SPEED = -560.0f;      // 玩家起跳初速度（y 轴向下为正）
    const float GRAVITY    = 1500.0f;      // 重力加速度

    const float BULLET_SPEED = 520.0f;     // 玩家子弹速度（向右）
    const float BULLET_CD    = 0.15f;      // 射击冷却

    const int   ENEMY_TOTAL        = 12;   // 本关敌人总数，全部消灭即获胜
    const float ENEMY_SPEED        = 55.0f;// 敌人移动放慢，给玩家操作时间
    const float ENEMY_JUMP_SPEED   = -540.0f;
    const float ENEMY_JUMP_MIN     = 1.0f;
    const float ENEMY_JUMP_MAX     = 2.8f;
    const float ENEMY_SENSE_X      = 220.0f;
    const float ENEMY_BULLET_SPEED = 210.0f;
    const float ENEMY_FIRE_MIN     = 2.8f; // 敌人射击间隔下限（低频）
    const float ENEMY_FIRE_MAX     = 4.5f;
    const float SPAWN_CD           = 1.6f;
}

struct Rect
{
    float x, y, w, h;
};

struct Platform
{
    Rect box;
};

// AABB 矩形碰撞检测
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

// 强制抢到前台和键盘焦点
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

// 低级键盘钩子：游戏键只转发给游戏窗口，并阻止它们进入其它程序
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
                PostMessage(g_gameWnd, down ? WM_KEYDOWN : WM_KEYUP, vk, 0);
                return 1;   // 吃掉按键，不再传给桌面或其它窗口
            }
        }
    }

    return CallNextHookEx(g_keyHook, nCode, wp, lp);
}

// 地面和一块浮空平台：地面不可穿过，浮空平台从上方落下时可站立
std::vector<Platform> g_platforms =
{
    { { 0,   GameConfig::GROUND_Y, GameConfig::WINDOW_W, GameConfig::WINDOW_H - GameConfig::GROUND_Y } },
    { { 520, 430, 140, 16 } }
};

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
        bool left  = keyDown('A');
        bool right = keyDown('D');
        float dir = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);

        // 水平移动 + 屏幕左右边界限制（不能走出屏幕）
        player.vx = dir * GameConfig::MOVE_SPEED;
        player.box.x += player.vx * dt;
        if (player.box.x < 0)
            player.box.x = 0;
        if (player.box.x > GameConfig::WINDOW_W - player.box.w)
            player.box.x = GameConfig::WINDOW_W - player.box.w;

        // W 跳跃：只在“刚按下”且站在地面时生效
        bool jumpPressed = keyDown('W');
        if (jumpPressed && !jumpPressedLast && player.onGround)
        {
            player.vy = GameConfig::JUMP_SPEED;
            player.onGround = false;
        }
        jumpPressedLast = jumpPressed;

        // 垂直移动：重力 + 位移
        float oldY = player.box.y;
        player.vy += GameConfig::GRAVITY * dt;
        player.box.y += player.vy * dt;
        player.onGround = false;

        // 平台碰撞：只有下落且上一帧底部在平台顶部之上时才落地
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

        // 屏幕顶部限制（不能跳出屏幕）
        if (player.box.y < 0)
        {
            player.box.y = 0;
            if (player.vy < 0) player.vy = 0;
        }

        // 兜底：掉到屏幕底部之外时拉回
        if (player.box.y > GameConfig::WINDOW_H - player.box.h)
        {
            player.box.y = GameConfig::WINDOW_H - player.box.h;
            player.vy = 0;
            player.onGround = true;
        }
    }

    void draw()
    {
        setfillcolor(RGB(60, 160, 240));
        fillrectangle((int)player.box.x, (int)player.box.y,
                      (int)(player.box.x + player.box.w),
                      (int)(player.box.y + player.box.h));

        // 简单“枪口”色块，提示子弹从右侧发出
        setfillcolor(YELLOW);
        fillrectangle((int)(player.box.x + player.box.w - 4),
                      (int)(player.box.y + 14),
                      (int)(player.box.x + player.box.w + 4),
                      (int)(player.box.y + 22));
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

    void draw()
    {
        for (const auto& b : bullets)
        {
            setfillcolor(b.side == 0 ? YELLOW : RGB(255, 120, 40));
            fillrectangle((int)b.box.x, (int)b.box.y,
                          (int)(b.box.x + b.box.w),
                          (int)(b.box.y + b.box.h));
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

    void draw()
    {
        for (const auto& e : enemies)
        {
            if (!e.active) continue;

            // 空中橙色、地面红色，跳跃状态一眼可见
            setfillcolor(e.onGround ? RGB(230, 70, 70) : RGB(255, 150, 50));
            fillrectangle((int)e.box.x, (int)e.box.y,
                          (int)(e.box.x + e.box.w),
                          (int)(e.box.y + e.box.h));

            // 眼睛朝向移动方向
            setfillcolor(RGB(255, 240, 190));
            int eyeX = e.vx < 0 ? (int)e.box.x + 5
                                : (int)(e.box.x + e.box.w - 11);
            fillrectangle(eyeX, (int)e.box.y + 7,
                          eyeX + 6, (int)e.box.y + 13);
        }
    }
}

// ============================================================
// 绘制整帧画面
// ============================================================
void drawScene(int score, bool gameOver, bool victory)
{
    cleardevice();

    // 背景
    setfillcolor(RGB(25, 30, 55));
    fillrectangle(0, 0, GameConfig::WINDOW_W, GameConfig::WINDOW_H);

    // 平台（地面 + 浮空平台）
    setfillcolor(RGB(90, 100, 120));
    for (const auto& plat : g_platforms)
    {
        const Rect& p = plat.box;
        fillrectangle((int)p.x, (int)p.y,
                      (int)(p.x + p.w), (int)(p.y + p.h));
    }

    PlayerModule::draw();
    BulletModule::draw();
    EnemyModule::draw();

    // HUD
    setbkmode(TRANSPARENT);
    settextstyle(18, 0, _T("Consolas"));
    setcolor(WHITE);
    TCHAR buf[64];
    wsprintf(buf, _T("SCORE: %d   KILLS: %d/%d"), score,
             EnemyModule::spawnedCount - (int)EnemyModule::enemies.size(),
             GameConfig::ENEMY_TOTAL);
    outtextxy(12, 10, buf);
    outtextxy(12, 34, _T("A/D Move  W Jump  J Shoot  ESC Quit"));

    if (gameOver || victory)
    {
        setfillcolor(RGB(15, 15, 25));
        fillrectangle(180, 220, 620, 380);
        settextstyle(38, 0, _T("Consolas"));
        if (victory)
        {
            setcolor(RGB(120, 255, 140));
            outtextxy(290, 260, _T("YOU WIN!"));
        }
        else
        {
            setcolor(RGB(255, 90, 90));
            outtextxy(275, 260, _T("GAME OVER"));
        }
        settextstyle(18, 0, _T("Consolas"));
        setcolor(WHITE);
        outtextxy(285, 325, _T("Press R to restart"));
    }

    FlushBatchDraw();
}

// ============================================================
// 主逻辑：固定步长更新 + 限帧绘制
// ============================================================
int gameMain()
{
    initgraph(GameConfig::WINDOW_W, GameConfig::WINDOW_H);
    setbkcolor(RGB(25, 30, 55));
    BeginBatchDraw();

    // 抢焦点 + 安装键盘钩子：游戏键只进游戏，不进桌面/聊天框
    g_gameWnd = GetHWnd();
    forceForeground(g_gameWnd);
    g_keyHook = SetWindowsHookEx(WH_KEYBOARD_LL, KeyboardHook,
                                 GetModuleHandle(nullptr), 0);

    PlayerModule::reset();
    BulletModule::reset();
    EnemyModule::reset();

    bool gameOver = false;
    bool victory = false;
    bool jumpPressedLast = false;
    int score = 0;

    DWORD lastTime = GetTickCount();
    float accumulator = 0.0f;

    while (true)
    {
        DWORD now = GetTickCount();
        accumulator += (now - lastTime) / 1000.0f;
        lastTime = now;
        if (accumulator > 0.25f) accumulator = 0.25f;  // 防止卡顿后一次性追帧

        // 把 EasyX 窗口收到的键盘消息转成按键状态表
        ExMessage msg;
        while (peekmessage(&msg, EX_KEY | EX_WINDOW))
        {
            if (msg.message == WM_KEYDOWN)
                g_keys[msg.vkcode & 0xFF] = true;
            else if (msg.message == WM_KEYUP)
                g_keys[msg.vkcode & 0xFF] = false;
            else if (msg.message == WM_ACTIVATE)
                memset(g_keys, 0, sizeof(g_keys));  // 切走窗口时清空按键
        }

        // 焦点不在游戏窗口时清空按键，避免人物卡住一直走
        if (GetForegroundWindow() != g_gameWnd)
            memset(g_keys, 0, sizeof(g_keys));

        if (keyDown(VK_ESCAPE)) break;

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

                // 子弹击中敌人：敌人消失，子弹也消失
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

                // 清理被击中的敌人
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
            else
            {
                // 游戏结束后按 R 重开
                if (keyDown('R'))
                {
                    PlayerModule::reset();
                    BulletModule::reset();
                    EnemyModule::reset();
                    score = 0;
                    jumpPressedLast = false;
                    gameOver = false;
                    victory = false;
                }
            }
        }

        drawScene(score, gameOver, victory);

        // 限制到约 60 FPS，避免空转占满 CPU
        DWORD cost = GetTickCount() - now;
        if (cost < 1000 / GameConfig::FPS)
            Sleep(1000 / GameConfig::FPS - cost);
    }

    if (g_keyHook)
    {
        UnhookWindowsHookEx(g_keyHook);
        g_keyHook = nullptr;
    }
    g_gameWnd = nullptr;

    EndBatchDraw();
    closegraph();
    return 0;
}

// ============================================================
// 多入口兼容：控制台工程用 main；Windows 工程用 WinMain/wWinMain
// ============================================================
int main()
{
    return gameMain();
}

#ifndef UNICODE
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    return gameMain();
}
#else
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    return gameMain();
}
#endif
