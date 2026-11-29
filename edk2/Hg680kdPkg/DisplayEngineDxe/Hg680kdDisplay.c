// SPDX-License-Identifier: BSD-2-Clause-Patent

#include "FormDisplay.h"
#include "../Include/Hg680kdSetup.h"

#define BODY_COLOR    (EFI_BACKGROUND_LIGHTGRAY | EFI_BLUE)
#define BAR_COLOR     (EFI_BACKGROUND_BLUE | EFI_WHITE)
#define TAB_COLOR     (EFI_BACKGROUND_LIGHTGRAY | EFI_BLACK)
#define ACTIVE_COLOR  (EFI_BACKGROUND_CYAN | EFI_WHITE)
#define FIELD_COLOR   (EFI_BACKGROUND_BLUE | EFI_YELLOW)

#define MAX_ITEMS          16
#define TITLE_ROW          0
#define TAB_ROW            1
#define PANEL_TOP          2
#define PANEL_HEADING_ROW  (PANEL_TOP + 1)
#define FIRST_ITEM_ROW     (PANEL_HEADING_ROW + 1)
#define ONE_SECOND         10000000

typedef struct {
  EFI_STRING_ID    Label;
  EFI_STRING_ID    Help;
  EFI_STRING_ID    Value;
  EFI_QUESTION_ID  Action;
  CHAR16           PreviousValue[64];
} SETUP_ITEM;

typedef struct {
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *Out;
  FORM_DISPLAY_ENGINE_FORM         *Form;
  HG680KD_SETUP_SESSION            *Session;
  FORM_DISPLAY_ENGINE_STATEMENT    *Tabs[SETUP_FORM_EXIT];
  SETUP_ITEM                       Items[MAX_ITEMS];
  UINTN                            Count;
  UINTN                            Columns;
  UINTN                            Rows;
  UINTN                            LeftWidth;
  UINTN                            RightWidth;
  CHAR16                           *Line;
  INT32                            Mode;
  UINTN                            HelpWidth;
  UINTN                            Selected;
  UINTN                            NavigationRow;
  UINTN                            StatusRow;
} SETUP_VIEW;

STATIC EFI_GUID        mSetupFormset = HG680KD_SETUP_FORMSET_GUID;
STATIC EFI_GUID        mSetupSession = HG680KD_SETUP_SESSION_GUID;
STATIC EFI_HII_HANDLE  mLastHandle;
STATIC UINTN           mSelected[SETUP_FORM_EXIT];
STATIC UINTN           mLastItemCount;
STATIC BOOLEAN         mChromePainted;
STATIC UINTN           mPaintedColumns;
STATIC UINTN           mPaintedRows;
STATIC INT32           mPaintedMode;

STATIC
VOID
WriteAt (
  IN CONST SETUP_VIEW  *View,
  IN UINTN             Column,
  IN UINTN             Row,
  IN UINTN             Color,
  IN CONST CHAR16      *Text
  )
{
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *Out;

  Out = View->Out;
  if (Out->Mode->Attribute != (INT32)Color) {
    Out->SetAttribute (Out, Color);
  }

  Out->SetCursorPosition (Out, Column, Row);
  Out->OutputString (Out, (CHAR16 *)Text);
}

STATIC
VOID
Fill (
  OUT CHAR16  *Line,
  IN UINTN    Length,
  IN CHAR16   Glyph
  )
{
  UINTN  Index;

  for (Index = 0; Index < Length; Index++) {
    Line[Index] = Glyph;
  }

  Line[Length] = L'\0';
}

STATIC
VOID
CopyClipped (
  OUT CHAR16        *Destination,
  IN UINTN          Width,
  IN CONST CHAR16   *Text
  )
{
  if (Text != NULL) {
    CopyMem (Destination, Text, MIN (Width, StrLen (Text)) * sizeof (CHAR16));
  }
}

STATIC
VOID
DrawPanelRule (
  IN CONST SETUP_VIEW  *View,
  IN UINTN             Row,
  IN CHAR16            Left,
  IN CHAR16            Middle,
  IN CHAR16            Right
  )
{
  CHAR16  *Rule;

  Rule = View->Line;
  Fill (Rule, View->Columns, BOXDRAW_DOUBLE_HORIZONTAL);
  Rule[0]                 = Left;
  Rule[View->LeftWidth]   = Middle;
  Rule[View->Columns - 1] = Right;
  WriteAt (View, 0, Row, BODY_COLOR, Rule);
}

STATIC
VOID
DrawChrome (
  IN CONST SETUP_VIEW  *View
  )
{
  STATIC CONST CHAR16  *Shortcuts[] = {
    L"Keyboard Shortcuts",
    L"\x2190\x2192  Select Screen",
    L"\x2191\x2193  Select Item",
    L"Enter  Select",
    L"+/-  Change Option",
    L"F10  Save & Exit",
    L"Esc  Exit"
  };
  CONST CHAR16  *Identity;
  CONST CHAR16  *Footer;
  CHAR16        *Line;
  UINTN         Row;
  UINTN         Width;
  UINTN         Index;

  // Clear in the bar color so sub-cell GOP margins and the bottom-right
  // cell share the title and footer background.
  View->Out->EnableCursor (View->Out, FALSE);
  View->Out->SetAttribute (View->Out, BAR_COLOR);
  View->Out->ClearScreen (View->Out);
  Line     = View->Line;
  Width    = View->Columns;
  Identity = L"EDK II  /  RAM Session";
  Fill (Line, Width, L' ');
  CopyClipped (Line + 3, Width - 3, L"HG680KD Firmware Setup");
  CopyClipped (Line + Width - StrLen (Identity) - 3, StrLen (Identity), Identity);
  WriteAt (View, 0, TITLE_ROW, BAR_COLOR, Line);

  DrawPanelRule (View, PANEL_TOP, BOXDRAW_DOUBLE_DOWN_RIGHT, BOXDRAW_DOUBLE_DOWN_HORIZONTAL,
    BOXDRAW_DOUBLE_DOWN_LEFT);
  Fill (Line, Width, L' ');
  Line[0]               = BOXDRAW_DOUBLE_VERTICAL;
  Line[View->LeftWidth] = BOXDRAW_DOUBLE_VERTICAL;
  Line[Width - 1]       = BOXDRAW_DOUBLE_VERTICAL;
  for (Row = PANEL_HEADING_ROW; Row < View->Rows - 2; Row++) {
    WriteAt (View, 0, Row, BODY_COLOR, Line);
  }

  DrawPanelRule (View, View->Rows - 2, BOXDRAW_DOUBLE_UP_RIGHT, BOXDRAW_DOUBLE_UP_HORIZONTAL,
    BOXDRAW_DOUBLE_UP_LEFT);
  WriteAt (View, View->LeftWidth + 3, PANEL_HEADING_ROW, BODY_COLOR, L"Item Help");

  Fill (Line, View->RightWidth, BOXDRAW_HORIZONTAL);
  Line[0]                    = BOXDRAW_VERTICAL_DOUBLE_RIGHT;
  Line[View->RightWidth - 1] = BOXDRAW_VERTICAL_DOUBLE_LEFT;
  WriteAt (View, View->LeftWidth, View->NavigationRow - 1, BODY_COLOR, Line);
  for (Index = 0; Index < ARRAY_SIZE (Shortcuts); Index++) {
    WriteAt (View, View->LeftWidth + 3, View->NavigationRow + Index, BODY_COLOR, Shortcuts[Index]);
  }

  Footer = L"\x2190\x2192:Select Screen  \x2191\x2193:Select Item  Enter:Select  +/-:Change Opt.  F10:Save & Exit  ESC:Exit";
  if (StrLen (Footer) > Width - 3) {
    Footer = L"\x2190\x2192:Screen  \x2191\x2193:Item  Enter:Select  +/-:Change  F10:Save & Exit  ESC:Exit";
  }

  // Writing the bottom-right cell would scroll the UEFI text console.
  Fill (Line, Width - 1, L' ');
  CopyClipped (Line + 2, Width - 3, Footer);
  WriteAt (View, 0, View->Rows - 1, BAR_COLOR, Line);
}

STATIC
VOID
DrawTabs (
  IN CONST SETUP_VIEW  *View
  )
{
  CHAR16       *Line;
  CHAR16       *Title;
  EFI_IFR_REF  *Ref;
  UINTN        Tab;
  UINTN        Column;
  UINTN        Width;

  Line = View->Line;
  Fill (Line, View->Columns, L' ');
  WriteAt (View, 0, TAB_ROW, TAB_COLOR, Line);

  Column = 2;
  for (Tab = 0; Tab < ARRAY_SIZE (View->Tabs); Tab++) {
    if ((View->Tabs[Tab] == NULL) || (View->Columns - Column < 3)) {
      continue;
    }

    Ref   = (EFI_IFR_REF *)View->Tabs[Tab]->OpCode;
    Title = HiiGetString (View->Form->HiiHandle, Ref->Question.Header.Prompt, NULL);
    if (Title == NULL) {
      continue;
    }

    Width = MIN (StrLen (Title) + 4, View->Columns - Column);
    Fill (Line, Width, L' ');
    CopyClipped (Line + 2, Width - 2, Title);
    WriteAt (View, Column, TAB_ROW, View->Form->FormId == Ref->FormId ? ACTIVE_COLOR : TAB_COLOR, Line);
    Column = MIN (Column + Width + 1, View->Columns);
    FreePool (Title);
  }

  Title = HiiGetString (View->Form->HiiHandle, View->Form->FormTitle, NULL);
  Fill (Line, View->LeftWidth - 5, L' ');
  CopyClipped (Line, View->LeftWidth - 5, Title);
  WriteAt (View, 4, PANEL_HEADING_ROW, BODY_COLOR, Line);
  if (Title != NULL) {
    FreePool (Title);
  }
}

STATIC
BOOLEAN
IsClockItem (
  IN CONST SETUP_VIEW  *View,
  IN CONST SETUP_ITEM  *Item
  )
{
  return (View->Form->FormId == SETUP_FORM_MAIN) &&
         ((Item->Value == View->Session->DateToken) || (Item->Value == View->Session->TimeToken));
}

STATIC
VOID
DrawItem (
  IN OUT SETUP_VIEW  *View,
  IN     UINTN       Index,
  IN     BOOLEAN     ValueOnly
  )
{
  STATIC CONST UINTN  DateFieldStart[] = { 0, 5, 8 };
  STATIC CONST UINTN  TimeFieldStart[] = { 0, 3, 6 };
  SETUP_ITEM  *Item;
  CHAR16      *Line;
  CHAR16      *Label;
  CHAR16      *Value;
  UINTN       Width;
  UINTN       ValueSize;
  UINTN       ValueStart;
  UINTN       ValueField;
  UINTN       Color;
  UINTN       Offset;
  UINTN       FieldWidth;
  BOOLEAN     Date;

  Line = View->Line;
  Item = &View->Items[Index];
  Value = Item->Value == 0 ? NULL : HiiGetString (View->Form->HiiHandle, Item->Value, NULL);
  Width = View->LeftWidth - 4;
  ValueField = Width * 44 / 100;
  ValueSize = Value == NULL ? 0 : MIN (StrLen (Value), Width - ValueField - 3);
  if (ValueOnly && ((Value == NULL) || (StrCmp (Item->PreviousValue, Value) == 0))) {
    if (Value != NULL) {
      FreePool (Value);
    }

    return;
  }

  Color = View->Selected == Index ? BAR_COLOR : BODY_COLOR;
  Fill (Line, Width, L' ');
  ValueStart = Width;
  if (ValueSize != 0) {
    ValueStart = Width - ValueSize - 3;
    Line[ValueStart]             = L'[';
    Line[Width - 2]              = L']';
    CopyMem (Line + ValueStart + 1, Value, ValueSize * sizeof (CHAR16));
    StrnCpyS (Item->PreviousValue, ARRAY_SIZE (Item->PreviousValue), Value,
      ARRAY_SIZE (Item->PreviousValue) - 1);
  }

  if (!ValueOnly) {
    Line[0] = Item->Action != 0 ? L'>' : L' ';
    Label = HiiGetString (View->Form->HiiHandle, Item->Label, NULL);
    CopyClipped (Line + 2, (Item->Value == 0 ? Width : ValueField) - 3, Label);
    if (Label != NULL) {
      FreePool (Label);
    }

    WriteAt (View, 3, FIRST_ITEM_ROW + Index, Color, Line);
  } else {
    // Repaint the value field only. Its leading edge can move as digits change.
    WriteAt (View, 3 + ValueField, FIRST_ITEM_ROW + Index, Color, Line + ValueField);
  }

  if ((Index == View->Selected) && IsClockItem (View, Item) && (ValueSize == 10 || ValueSize == 8)) {
    Date = Item->Value == View->Session->DateToken;
    Offset = Date ? DateFieldStart[View->Session->ClockField] : TimeFieldStart[View->Session->ClockField];
    FieldWidth = (Date && (Offset == 0)) ? 4 : 2;
    CopyMem (Line, Value + Offset, FieldWidth * sizeof (CHAR16));
    Line[FieldWidth] = L'\0';
    WriteAt (View, 3 + ValueStart + 1 + Offset, FIRST_ITEM_ROW + Index, FIELD_COLOR, Line);
  }

  if (Value != NULL) {
    FreePool (Value);
  }
}

STATIC
VOID
DrawHelp (
  IN CONST SETUP_VIEW  *View
  )
{
  CHAR16        *Help;
  CONST CHAR16  *Text;
  UINTN         Count;
  UINTN         Row;
  CHAR16        *Line;

  Line = View->Line;
  Help = View->Count == 0 ? NULL : HiiGetString (
                                      View->Form->HiiHandle, View->Items[View->Selected].Help, NULL
                                      );
  Text = Help == NULL ? L"" : Help;
  for (Row = FIRST_ITEM_ROW; Row < View->NavigationRow - 1; Row++) {
    Count = MIN (StrLen (Text), View->HelpWidth);
    if (Text[Count] != L'\0' && Text[Count] != L' ') {
      while ((Count > 0) && (Text[Count] != L' ')) {
        Count--;
      }

      if (Count == 0) {
        Count = View->HelpWidth;
      }
    }

    Fill (Line, View->HelpWidth, L' ');
    CopyMem (Line, Text, Count * sizeof (CHAR16));
    WriteAt (View, View->LeftWidth + 3, Row, BODY_COLOR, Line);
    Text += Count;
    while (*Text == L' ') {
      Text++;
    }
  }

  if (Help != NULL) {
    FreePool (Help);
  }
}

STATIC
VOID
DrawStatus (
  IN CONST SETUP_VIEW  *View,
  IN BOOLEAN           ConfirmReset
  )
{
  CONST CHAR16  *Message;
  CHAR16        *Line;

  Line = View->Line;
  Message = View->Session->Status;
  if (ConfirmReset) {
    Message = L"Save changes and reset? Press Enter to confirm, Esc to cancel.";
  } else if ((Message[0] == L'\0') && View->Session->ClockChanged) {
    Message = L"Clock changes pending. F10 applies them to the virtual RTC.";
  }

  Fill (Line, View->LeftWidth - 5, L' ');
  CopyClipped (Line, View->LeftWidth - 5, Message);
  WriteAt (View, 4, View->StatusRow, ConfirmReset ? BAR_COLOR : BODY_COLOR, Line);
}

STATIC
VOID
LoadItems (
  IN OUT SETUP_VIEW  *View
  )
{
  LIST_ENTRY                     *Link;
  LIST_ENTRY                     *Head;
  FORM_DISPLAY_ENGINE_STATEMENT  *Statement;
  EFI_IFR_REF                    *Ref;
  EFI_IFR_TEXT                   *Text;
  EFI_IFR_ACTION                 *Action;
  SETUP_ITEM                     *Item;

  Head = &View->Form->StatementListHead;
  for (Link = GetFirstNode (Head); !IsNull (Head, Link); Link = GetNextNode (Head, Link)) {
    Statement = FORM_DISPLAY_ENGINE_STATEMENT_FROM_LINK (Link);
    if (Statement->OpCode->OpCode == EFI_IFR_REF_OP) {
      Ref = (EFI_IFR_REF *)Statement->OpCode;
      if ((Ref->FormId >= SETUP_FORM_MAIN) && (Ref->FormId <= SETUP_FORM_EXIT)) {
        View->Tabs[Ref->FormId - SETUP_FORM_MAIN] = Statement;
      }
    } else if (View->Count < ARRAY_SIZE (View->Items)) {
      Item = &View->Items[View->Count];
      if (Statement->OpCode->OpCode == EFI_IFR_TEXT_OP) {
        Text = (EFI_IFR_TEXT *)Statement->OpCode;
        Item->Label = Text->Statement.Prompt;
        Item->Help  = Text->Statement.Help;
        Item->Value = Text->TextTwo;
        View->Count++;
      } else if (Statement->OpCode->OpCode == EFI_IFR_ACTION_OP) {
        Action = (EFI_IFR_ACTION *)Statement->OpCode;
        Item->Label  = Action->Question.Header.Prompt;
        Item->Help   = Action->Question.Header.Help;
        Item->Action = Action->Question.QuestionId;
        View->Count++;
      }
    }
  }
}

STATIC
EFI_STATUS
UpdateLayout (
  IN OUT SETUP_VIEW  *View
  )
{
  EFI_STATUS  Status;
  UINTN       Columns;
  UINTN       Rows;
  INT32       Mode;
  CHAR16      *Line;

  Mode   = View->Out->Mode->Mode;
  Status = View->Out->QueryMode (View->Out, Mode, &Columns, &Rows);
  if (EFI_ERROR (Status) || (Columns < 80) || (Rows < 25)) {
    return EFI_DEVICE_ERROR;
  }

  if ((View->Line == NULL) || (Columns != View->Columns)) {
    Line = AllocatePool ((Columns + 1) * sizeof (*Line));
    if (Line == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    if (View->Line != NULL) {
      FreePool (View->Line);
    }

    View->Line = Line;
  }

  View->Mode          = Mode;
  View->Columns       = Columns;
  View->Rows          = Rows;
  View->LeftWidth     = Columns * 66 / 100;
  View->RightWidth    = Columns - View->LeftWidth;
  View->HelpWidth     = View->RightWidth - 5;
  View->NavigationRow = Rows - 9;
  View->StatusRow     = Rows - 3;
  return EFI_SUCCESS;
}

STATIC
VOID
DrawView (
  IN OUT SETUP_VIEW  *View,
  IN     BOOLEAN     ConfirmReset
  )
{
  UINTN  Index;

  if (!mChromePainted || (mPaintedColumns != View->Columns) ||
      (mPaintedRows != View->Rows) || (mPaintedMode != View->Mode))
  {
    DrawChrome (View);
    mLastItemCount  = 0;
    mChromePainted  = TRUE;
    mPaintedColumns = View->Columns;
    mPaintedRows    = View->Rows;
    mPaintedMode    = View->Mode;
  }

  DrawTabs (View);
  for (Index = 0; Index < View->Count; Index++) {
    DrawItem (View, Index, FALSE);
  }

  Fill (View->Line, View->LeftWidth - 4, L' ');
  for (; Index < mLastItemCount; Index++) {
    WriteAt (View, 3, FIRST_ITEM_ROW + Index, BODY_COLOR, View->Line);
  }

  mLastItemCount = View->Count;
  DrawHelp (View);
  DrawStatus (View, ConfirmReset);
}

STATIC
EFI_STATUS
ReadInput (
  IN OUT SETUP_VIEW  *View,
  OUT    USER_INPUT  *Input
  )
{
  EFI_EVENT      Events[2];
  EFI_INPUT_KEY  Key;
  EFI_STATUS     Status;
  EFI_STATUS     EditStatus;
  UINTN          EventCount;
  UINTN          Signal;
  UINTN          Previous;
  UINTN          Index;
  UINTN          Tab;
  BOOLEAN        ConfirmReset;
  SETUP_ITEM     *Item;

  EventCount = 1;
  Events[0] = gST->ConIn->WaitForKey;
  if ((View->Form->FormId == SETUP_FORM_MAIN) || (View->Form->FormId == SETUP_FORM_MONITOR)) {
    Status = gBS->CreateEvent (EVT_TIMER, TPL_APPLICATION, NULL, NULL, &Events[1]);
    if (!EFI_ERROR (Status)) {
      Status = gBS->SetTimer (Events[1], TimerPeriodic, ONE_SECOND);
      if (EFI_ERROR (Status)) {
        gBS->CloseEvent (Events[1]);
      } else {
        EventCount++;
      }
    }

    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  ConfirmReset = FALSE;
  while (!EFI_ERROR (Status = gBS->WaitForEvent (EventCount, Events, &Signal))) {
    Status = UpdateLayout (View);
    if (EFI_ERROR (Status)) {
      break;
    }

    if ((View->Columns != mPaintedColumns) || (View->Rows != mPaintedRows) || (View->Mode != mPaintedMode)) {
      DrawView (View, ConfirmReset);
    }

    if (Signal == 1) {
      View->Session->Refresh (View->Form->FormId);
      for (Index = 0; Index < View->Count; Index++) {
        if (View->Items[Index].Value != 0) {
          DrawItem (View, Index, TRUE);
        }
      }

      continue;
    }

    if (EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
      continue;
    }

    if (ConfirmReset) {
      if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
        View->Session->Action = SETUP_SAVE_RESET;
        break;
      }

      if (Key.ScanCode == SCAN_ESC) {
        ConfirmReset = FALSE;
        DrawStatus (View, FALSE);
      }

      continue;
    }

    View->Session->Status[0] = L'\0';
    if ((Key.ScanCode == SCAN_LEFT) || (Key.ScanCode == SCAN_RIGHT)) {
      Tab = View->Form->FormId - SETUP_FORM_MAIN;
      Tab = (Tab + (Key.ScanCode == SCAN_RIGHT ? 1 : ARRAY_SIZE (View->Tabs) - 1)) % ARRAY_SIZE (View->Tabs);
      if (View->Tabs[Tab] != NULL) {
        Input->SelectedStatement = View->Tabs[Tab];
        break;
      }
    } else if (Key.ScanCode == SCAN_ESC) {
      View->Session->Action = SETUP_DISCARD_EXIT;
      break;
    } else if (Key.ScanCode == SCAN_F10) {
      ConfirmReset = TRUE;
    } else if (View->Count != 0) {
      Previous = View->Selected;
      if ((Key.ScanCode == SCAN_UP) || (Key.ScanCode == SCAN_DOWN)) {
        View->Selected = (Previous + (Key.ScanCode == SCAN_DOWN ? 1 : View->Count - 1)) % View->Count;
        View->Session->ClockField = 0;
        DrawItem (View, Previous, FALSE);
        DrawItem (View, View->Selected, FALSE);
        DrawHelp (View);
      }

      Item = &View->Items[View->Selected];
      if ((Key.UnicodeChar == CHAR_CARRIAGE_RETURN) && (Item->Action != 0)) {
        if (Item->Action == SETUP_SAVE_RESET) {
          ConfirmReset = TRUE;
        } else {
          View->Session->Action = Item->Action;
          break;
        }
      } else if (IsClockItem (View, Item)) {
        if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
          View->Session->ClockField = (View->Session->ClockField + 1) % 3;
          DrawItem (View, View->Selected, FALSE);
        } else if ((Key.UnicodeChar == L'+') || (Key.UnicodeChar == L'-')) {
          EditStatus = View->Session->AdjustClock (
                        Item->Value == View->Session->DateToken,
                        Key.UnicodeChar == L'+' ? 1 : -1
                        );
          if (EFI_ERROR (EditStatus)) {
            UnicodeSPrint (View->Session->Status, sizeof (View->Session->Status), L"Clock edit returned %r", EditStatus);
          }

          View->Session->Refresh (View->Form->FormId);
          for (Index = 0; Index < View->Count; Index++) {
            DrawItem (View, Index, TRUE);
          }
        }
      }
    }

    DrawStatus (View, ConfirmReset);
  }

  if (EventCount == 2) {
    gBS->CloseEvent (Events[1]);
  }

  if (View->Session->Action != 0) {
    Input->Action = BROWSER_ACTION_EXIT;
  }

  return Status;
}

VOID
Hg680kdClearDisplay (
  VOID
  )
{
  mChromePainted = FALSE;
}

EFI_STATUS
Hg680kdDisplayForm (
  IN  FORM_DISPLAY_ENGINE_FORM  *Form,
  OUT USER_INPUT                *Input
  )
{
  SETUP_VIEW  View;
  EFI_STATUS  Status;

  if ((Input == NULL) || (Form->FormId < SETUP_FORM_MAIN) || (Form->FormId > SETUP_FORM_EXIT) ||
      !CompareGuid (&Form->FormSetGuid, &mSetupFormset))
  {
    return EFI_UNSUPPORTED;
  }

  ZeroMem (&View, sizeof (View));
  Status = gBS->LocateProtocol (&mSetupSession, NULL, (VOID **)&View.Session);
  if (EFI_ERROR (Status) || (View.Session->HiiHandle != Form->HiiHandle)) {
    return EFI_UNSUPPORTED;
  }

  View.Form = Form;
  View.Out = gST->ConOut;
  Status = UpdateLayout (&View);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  View.Session->Form = Form->FormId;
  if (mLastHandle != Form->HiiHandle) {
    ZeroMem (mSelected, sizeof (mSelected));
    mLastHandle = Form->HiiHandle;
    mChromePainted = FALSE;
  }

  LoadItems (&View);
  View.Selected = View.Count == 0 ? 0 : MIN (mSelected[Form->FormId - SETUP_FORM_MAIN], View.Count - 1);
  View.Session->Refresh (Form->FormId);
  DrawView (&View, FALSE);
  ZeroMem (Input, sizeof (*Input));
  Status = ReadInput (&View, Input);
  mSelected[Form->FormId - SETUP_FORM_MAIN] = View.Selected;
  FreePool (View.Line);
  return Status;
}
