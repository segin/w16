/*
 * w32cc.c - W32CC.EXE, a Win32 probe of Win32s's COMCTL32 controls
 * (ARCHITECTURE.md 12.23a): one window with a toolbar (the standard
 * bitmap), a status bar in three parts, a progress bar, a trackbar, an
 * up-down control on an edit, a hotkey, a header, a tab control, a list
 * view (report view) and a tree view, left on the screen to be compared
 * (tests/win32s/ownrun.sh's screen.ppm, 3.1's Win32s against w16's own).
 * C:\W32CC.LOG gets what the controls answer.
 */
#include <windows.h>
#include <commctrl.h>

static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32CC.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

static void line(const char *what, DWORD v)
{
    char b[96];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

void w32ccmain(void)
{
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HWND w, c, e;
    MSG msg;
    TBBUTTON tb[4];
    TBADDBITMAP ab;
    int parts[3] = { 120, 260, -1 };
    HDITEMA hd;
    TCITEMA ti;
    LVCOLUMNA lc;
    LVITEMA li;
    TVINSERTSTRUCTA tv;
    HTREEITEM root, k;
    RECT rc;
    LVFINDINFOA fi;
    TVITEMA tvi;
    char txt[32];
    int i;

    CloseHandle(CreateFileA("C:\\W32CC.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    InitCommonControls();
    wc.style = 0;
    wc.lpfnWndProc = wndproc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "W32CC";
    RegisterClassA(&wc);
    w = CreateWindowA("W32CC", "W32CC", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 480,
                      NULL, NULL, hi, NULL);

    /* a toolbar: four of the standard bitmap's buttons, a separator */
    c = CreateWindowA(TOOLBARCLASSNAME, NULL, WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, w, (HMENU)1, hi, NULL);
    SendMessageA(c, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    ab.hInst = HINST_COMMCTRL;
    ab.nID = IDB_STD_SMALL_COLOR;
    line("tb.addbitmap", SendMessageA(c, TB_ADDBITMAP, 15, (LPARAM)&ab));
    for (i = 0; i < 4; i++) {
        tb[i].iBitmap = i == 2 ? 0 : (i < 2 ? STD_FILENEW + i : STD_CUT);
        tb[i].idCommand = 100 + i;
        tb[i].fsState = TBSTATE_ENABLED;
        tb[i].fsStyle = i == 2 ? TBSTYLE_SEP : TBSTYLE_BUTTON;
        tb[i].dwData = 0;
        tb[i].iString = 0;
    }
    line("tb.add", SendMessageA(c, TB_ADDBUTTONS, 4, (LPARAM)tb));
    line("tb.count", SendMessageA(c, TB_BUTTONCOUNT, 0, 0));
    SendMessageA(c, TB_AUTOSIZE, 0, 0);

    /* a status bar in three parts */
    c = CreateStatusWindowA(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, "Ready", w, 2);
    line("sb.parts", SendMessageA(c, SB_SETPARTS, 3, (LPARAM)parts));
    SendMessageA(c, SB_SETTEXTA, 1, (LPARAM)"Part two");
    SendMessageA(c, SB_SETTEXTA, 2 | SBT_POPOUT, (LPARAM)"Three");

    /* a progress bar at 40 of 100 */
    c = CreateWindowA(PROGRESS_CLASSA, NULL, WS_CHILD | WS_VISIBLE, 10, 40, 300, 20, w, (HMENU)3, hi, NULL);
    SendMessageA(c, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    line("pb.pos", SendMessageA(c, PBM_SETPOS, 40, 0));

    /* a trackbar 0..10 at 3, ticks */
    c = CreateWindowA(TRACKBAR_CLASSA, NULL, WS_CHILD | WS_VISIBLE | TBS_AUTOTICKS, 10, 70, 300, 30,
                      w, (HMENU)4, hi, NULL);
    SendMessageA(c, TBM_SETRANGE, TRUE, MAKELPARAM(0, 10));
    SendMessageA(c, TBM_SETPOS, TRUE, 3);
    line("tk.pos", SendMessageA(c, TBM_GETPOS, 0, 0));

    /* an up-down on an edit */
    e = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 10, 110, 80, 22,
                        w, (HMENU)5, hi, NULL);
    c = CreateUpDownControl(WS_CHILD | WS_VISIBLE | UDS_ALIGNRIGHT | UDS_SETBUDDYINT, 0, 0, 0, 0, w, 6,
                            hi, e, 99, 0, 42);
    line("ud.pos", SendMessageA(c, UDM_GETPOS, 0, 0));

    /* a hotkey: Ctrl+A */
    c = CreateWindowA(HOTKEY_CLASSA, NULL, WS_CHILD | WS_VISIBLE | WS_BORDER, 120, 110, 150, 22,
                      w, (HMENU)7, hi, NULL);
    SendMessageA(c, HKM_SETHOTKEY, MAKEWORD('A', HOTKEYF_CONTROL), 0);
    line("hk.get", SendMessageA(c, HKM_GETHOTKEY, 0, 0));

    /* a header of three items */
    c = CreateWindowA(WC_HEADERA, NULL, WS_CHILD | WS_VISIBLE | HDS_BUTTONS, 10, 140, 300, 24,
                      w, (HMENU)8, hi, NULL);
    for (i = 0; i < 3; i++) {
        hd.mask = HDI_TEXT | HDI_WIDTH | HDI_FORMAT;
        hd.cxy = 90 + 10 * i;
        hd.pszText = i == 0 ? "Name" : i == 1 ? "Size" : "Type";
        hd.fmt = HDF_STRING | (i == 1 ? HDF_RIGHT : HDF_LEFT);
        SendMessageA(c, HDM_INSERTITEMA, i, (LPARAM)&hd);
    }
    line("hd.count", SendMessageA(c, HDM_GETITEMCOUNT, 0, 0));

    /* a tab control of three tabs */
    c = CreateWindowA(WC_TABCONTROLA, NULL, WS_CHILD | WS_VISIBLE, 330, 40, 290, 120, w, (HMENU)9, hi, NULL);
    for (i = 0; i < 3; i++) {
        ti.mask = TCIF_TEXT;
        ti.pszText = i == 0 ? "General" : i == 1 ? "View" : "Options";
        SendMessageA(c, TCM_INSERTITEMA, i, (LPARAM)&ti);
    }
    SendMessageA(c, TCM_SETCURSEL, 1, 0);
    line("tc.count", SendMessageA(c, TCM_GETITEMCOUNT, 0, 0));

    /* a list view, report view: two columns, three items */
    c = CreateWindowExA(WS_EX_CLIENTEDGE, WC_LISTVIEWA, NULL, WS_CHILD | WS_VISIBLE | LVS_REPORT,
                        10, 175, 300, 150, w, (HMENU)10, hi, NULL);
    for (i = 0; i < 2; i++) {
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        lc.cx = 140;
        lc.pszText = i ? "Value" : "Item";
        lc.iSubItem = i;
        SendMessageA(c, LVM_INSERTCOLUMNA, i, (LPARAM)&lc);
    }
    for (i = 0; i < 3; i++) {
        char t[16];
        wsprintfA(t, "Item %d", i + 1);
        li.mask = LVIF_TEXT;
        li.iItem = i;
        li.iSubItem = 0;
        li.pszText = t;
        SendMessageA(c, LVM_INSERTITEMA, 0, (LPARAM)&li);
        wsprintfA(t, "%d", (i + 1) * 10);
        li.iSubItem = 1;
        SendMessageA(c, LVM_SETITEMTEXTA, i, (LPARAM)&li);
    }
    line("lv.count", SendMessageA(c, LVM_GETITEMCOUNT, 0, 0));
    rc.left = LVIR_BOUNDS;
    line("lv.rect", SendMessageA(c, LVM_GETITEMRECT, 1, (LPARAM)&rc));
    line("lv.rect.lt", MAKELONG(rc.left, rc.top));
    line("lv.rect.rb", MAKELONG(rc.right, rc.bottom));
    line("lv.colw", SendMessageA(c, LVM_GETCOLUMNWIDTH, 1, 0));
    li.iSubItem = 1;
    li.pszText = txt;
    li.cchTextMax = sizeof txt;
    line("lv.text", SendMessageA(c, LVM_GETITEMTEXTA, 1, (LPARAM)&li));
    line("lv.next", SendMessageA(c, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_ALL));
    line("lv.nextsel", SendMessageA(c, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED));
    fi.flags = LVFI_STRING;
    fi.psz = "item 3";
    line("lv.find", SendMessageA(c, LVM_FINDITEMA, (WPARAM)-1, (LPARAM)&fi));
    line("lv.perpage", SendMessageA(c, LVM_GETCOUNTPERPAGE, 0, 0));
    line("lv.top", SendMessageA(c, LVM_GETTOPINDEX, 0, 0));

    /* a tree view: a root with two children, expanded */
    c = CreateWindowExA(WS_EX_CLIENTEDGE, WC_TREEVIEWA, NULL,
                        WS_CHILD | WS_VISIBLE | TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT,
                        330, 175, 290, 150, w, (HMENU)11, hi, NULL);
    tv.hParent = TVI_ROOT;
    tv.hInsertAfter = TVI_LAST;
    tv.item.mask = TVIF_TEXT;
    tv.item.pszText = "Root";
    root = (HTREEITEM)SendMessageA(c, TVM_INSERTITEMA, 0, (LPARAM)&tv);
    tv.hParent = root;
    tv.item.pszText = "First";
    SendMessageA(c, TVM_INSERTITEMA, 0, (LPARAM)&tv);
    tv.item.pszText = "Second";
    SendMessageA(c, TVM_INSERTITEMA, 0, (LPARAM)&tv);
    SendMessageA(c, TVM_EXPAND, TVE_EXPAND, (LPARAM)root);
    line("tv.count", SendMessageA(c, TVM_GETCOUNT, 0, 0));
    line("tv.indent", SendMessageA(c, TVM_GETINDENT, 0, 0));
    line("tv.visible", SendMessageA(c, TVM_GETVISIBLECOUNT, 0, 0));
    k = (HTREEITEM)SendMessageA(c, TVM_GETNEXTITEM, TVGN_CHILD, (LPARAM)root);
    k = (HTREEITEM)SendMessageA(c, TVM_GETNEXTITEM, TVGN_NEXT, (LPARAM)k);
    *(HTREEITEM *)&rc = k;
    line("tv.rect", SendMessageA(c, TVM_GETITEMRECT, TRUE, (LPARAM)&rc));
    line("tv.rect.lt", MAKELONG(rc.left, rc.top));
    line("tv.rect.rb", MAKELONG(rc.right, rc.bottom));
    *(HTREEITEM *)&rc = root;
    SendMessageA(c, TVM_GETITEMRECT, FALSE, (LPARAM)&rc);
    line("tv.rect0.lt", MAKELONG(rc.left, rc.top));
    line("tv.rect0.rb", MAKELONG(rc.right, rc.bottom));
    tvi.mask = TVIF_TEXT | TVIF_STATE | TVIF_CHILDREN;
    tvi.hItem = root;
    tvi.pszText = txt;
    tvi.cchTextMax = sizeof txt;
    tvi.stateMask = 0xFF;
    line("tv.item", SendMessageA(c, TVM_GETITEMA, 0, (LPARAM)&tvi));
    line("tv.state", tvi.state);
    line("tv.children", tvi.cChildren);
    line("tv.parent", SendMessageA(c, TVM_GETNEXTITEM, TVGN_PARENT, (LPARAM)k) == (LRESULT)root);
    line("tv.prevvis", SendMessageA(c, TVM_GETNEXTITEM, TVGN_PREVIOUSVISIBLE, (LPARAM)root));
    line("tv.caret", SendMessageA(c, TVM_GETNEXTITEM, TVGN_CARET, 0));

    put("W32CC end\r\n");
    while (GetMessageA(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    ExitProcess(0);
}
