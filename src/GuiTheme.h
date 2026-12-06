#pragma once

class MainWindow;

enum class GuiTheme { System, Light, Dark };

GuiTheme savedGuiTheme();
void applySavedGuiTheme();
void applySidebarIcons(MainWindow& window);
bool applyGuiTheme(GuiTheme theme);
