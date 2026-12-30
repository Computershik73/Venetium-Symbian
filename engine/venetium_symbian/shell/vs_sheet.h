// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Lists and settings over all of the screen, as iOS 6 has them: a dark bar with a
// title and a button at either side, pages that open from each other, and lists of
// groups with round corners.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_SHEET_H_
#define VENETIUM_SYMBIAN_SHELL_VS_SHEET_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_ui.h"

namespace venetium {

class Sheet : public View, public Overlay {
 public:
  Sheet();
  ~Sheet() override;
  // Over the browser, with its first page: with "Done" (or |leave|) at its left, or
  // at its right.
  static Sheet* Open(const std::u16string& title, std::unique_ptr<View> page, const std::u16string& leave,
                     bool leave_at_right = false);
  void Push(const std::u16string& title, std::unique_ptr<View> page);
  void Pop();
  void Close();
  // The front page's button at the right; empty: none.
  void SetRight(const std::u16string& word, Action action, bool strong = false);
  void EnableRight(bool enabled);

  Overlay* AsOverlay() override { return this; }
  void GoBack() override { Pop(); }
  bool Press(const std::u16string& words) override;
  void Layout() override;
  void Draw(Painter& painter) override;
  bool TouchDown(const gfx::Point& at) override { return true; }

 private:
  class BarWord;
  struct Page {
    std::u16string title;
    raw_ptr<View> view;
    std::u16string right;
    Action right_action;
    bool right_strong = false, right_enabled = true;
  };
  void ShowBar();
  std::vector<Page> pages_;
  raw_ptr<BarWord> left_, right_;
  std::u16string leave_;
  bool leave_at_right_ = false;
};

// A list of groups.
struct Item {
  Item();
  Item(const Item&);
  ~Item();
  std::u16string title;
  std::u16string detail;   // at the right, paler
  std::u16string below;    // smaller, under the title
  enum Kind { kPlain, kOpens, kSwitch, kCheck, kButton } kind = kPlain;
  bool on = false;         // a switch's, a check's
  bool dim = false;
  bool link = false;       // (a button: that nothing is lost by)
  Action tap;
  Action erase;
  int height = 0;          // points; 0: as it needs
};
class GroupList : public Table {
 public:
  GroupList();
  ~GroupList() override;
  // Fills it, and again when something in it changed: |fill| calls the four below.
  void Fill(std::function<void(GroupList&)> fill);
  void Refill();
  void Header(const std::u16string& title);  // begins a group
  void Add(const Item& item);
  void Footer(const std::u16string& text);
  // Something drawn over the groups.
  void Banner(int height, std::function<void(Painter&, const gfx::Rect&)> draw);
  // The place of the |index|th item, in the content.
  gfx::Rect FrameOf(int index) const;
  void Layout() override;
  bool TapRow(const std::u16string& words) override;

 private:
  void EndGroup();
  std::function<void(GroupList&)> fill_;
  std::vector<Row> rows_;
  std::vector<Item> group_;
  std::vector<int> item_rows_;
  std::vector<std::pair<std::u16string, Action>> named_;
  bool refilling_ = false;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_SHEET_H_
