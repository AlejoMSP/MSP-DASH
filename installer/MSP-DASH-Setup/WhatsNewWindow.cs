// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// WhatsNewWindow.cs - the changes and bug fixes of an update (1a): before it ("Update" / "Later") and once after it.
// The text is the GitHub release notes, shown as plain text (Markdown marks trimmed).
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace MspDashSetup
{
    public class WhatsNewWindow : Window
    {
        public WhatsNewWindow(Window owner, string title, string notes, string okText, string cancelText)
        {
            Owner = owner; Title = title; Width = 720; Height = 560; WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Background = new SolidColorBrush(Color.FromRgb(0x0B, 0x16, 0x30));
            var root = new DockPanel { Margin = new Thickness(18) };
            var head = new TextBlock { Text = title, FontSize = 20, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 0, 0, 12), Foreground = Brushes.White };
            DockPanel.SetDock(head, Dock.Top); root.Children.Add(head);
            var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 12, 0, 0) };
            DockPanel.SetDock(buttons, Dock.Bottom); root.Children.Add(buttons);
            if (cancelText != null) { var c = new Button { Content = cancelText, MinWidth = 90, Margin = new Thickness(0, 0, 8, 0) }; c.Click += (s, e) => { DialogResult = false; }; buttons.Children.Add(c); }
            var ok = new Button { Content = okText, MinWidth = 90, IsDefault = true }; ok.Click += (s, e) => { DialogResult = true; }; buttons.Children.Add(ok);
            var box = new TextBox
            {
                Text = Clean(notes), IsReadOnly = true, TextWrapping = TextWrapping.Wrap, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                FontFamily = new FontFamily("Segoe UI"), FontSize = 14, Background = new SolidColorBrush(Color.FromRgb(0x05, 0x0B, 0x1A)),
                Foreground = new SolidColorBrush(Color.FromRgb(0xE6, 0xF4, 0xFF)), BorderThickness = new Thickness(0), Padding = new Thickness(10)
            };
            root.Children.Add(box);
            Content = root;
        }
        static string Clean(string md)
        {
            if (string.IsNullOrWhiteSpace(md)) return "No notes were published for this version.";
            var t = md.Replace("\r\n", "\n");
            t = Regex.Replace(t, "^#+\\s*", "", RegexOptions.Multiline);
            t = Regex.Replace(t, "\\*\\*(.+?)\\*\\*", "$1");
            t = Regex.Replace(t, "`([^`]*)`", "$1");
            t = Regex.Replace(t, "\\[([^\\]]+)\\]\\([^)]+\\)", "$1");
            t = Regex.Replace(t, "^\\s*[-*]\\s+", "  • ", RegexOptions.Multiline);
            return t.Trim();
        }
    }
}
