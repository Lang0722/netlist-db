; From a netlist to the schematic it was written from, and back.
; Circuit Workbench sends this to Virtuoso. It opens a schematic for reading,
; selects and zooms (CwbJump). For the way back, the menu of a right click in a
; schematic gets an entry, and its toolbar a button that writes the netlist
; (CwbMenu, CwbNetlist). It changes a schematic only in CwbChange, which leaves
; it unsaved. It saves one only in CwbKeep, and before a netlist is written. The
; user asks for each of them.
; The definitions are made once in a Virtuoso session, not at every jump.

unless(boundp('CwbVersion) && CwbVersion == 13
progn(

; ---------------------------------------------------------------- names

; A name as hspiceD writes it: lower case, and I1<0> becomes i1_0.
procedure(CwbPlain(name)
    buildString(parseString(
        buildString(parseString(lowerCase(name) "<") "_") ">") "")
)

; The same without any special character, for sites with their own rules.
procedure(CwbLoose(name)
    rexCompile("[^a-z0-9]")
    buildString(parseString(rexReplace(lowerCase(name) "_" 0) "_") "_")
)

; The names behind one name: I1<1:0> is I1<1> and I1<0>.
procedure(CwbMembers(name)
    if(index(name "<") || index(name ",") then
        or(car(errset(dbProduceMemName(name))) list(name))
    else
        list(name))
)

; What the first word of a line can be called in the schematic, best first.
; hspiceD puts the letter that HSPICE needs in front, if the name does not
; begin with it: M0 made of a subcircuit is xm0, I0 is xi0, XI5 stays xi5.
procedure(CwbWords(word)
    let((tail)
        tail = substring(word 2)
        cond(
            (!tail list(list(word)))
            (substring(tail 1 1) == substring(word 1 1)
                list(list(word) list(tail)))
            (t list(list(word tail)))))
)

; A table from a name in the netlist to a list of (instance or net, name).
; HOW makes the name of the netlist: 'CwbPlain or 'CwbLoose.
procedure(CwbTable(things how)
    let((names key)
        names = makeTable("CwbNames" nil)
        foreach(thing things
            foreach(name CwbMembers(thing~>name)
                key = apply(how list(name))
                names[key] = cons(list(thing name) names[key])))
        names)
)

; The instances that a line of the netlist can stand for. WORD is the first
; word of the line, OF the cell or model on it: when two instances fit (I0
; and XI0 are both xi0) it decides.
procedure(CwbPick(names how word of)
    let((hits right)
        foreach(rank CwbWords(lowerCase(word))
            unless(hits
                foreach(one rank
                    hits = append(names[apply(how list(one))] hits))))
        right = when(of
            setof(hit hits lowerCase(car(hit)~>cellName) == lowerCase(of)))
        or(right hits))
)

; The nets that carry a name of the netlist.
procedure(CwbPickNet(names how word)
    or(names[apply(how list(lowerCase(word)))]
        when(word == "0" names[apply(how list("gnd!"))]))
)

; Devices of a schematic: what is not a pin.
procedure(CwbParts(cv)
    setof(inst cv~>instances inst~>purpose != "pin")
)

; All that is asked for, in one go: a list of (word hits figures). Exact names
; first, then, for what is still open, names without special characters.
procedure(CwbFind(cv insts nets)
    let((parts names near answer hits figs)
        parts = CwbParts(cv)
        when(insts names = CwbTable(parts 'CwbPlain))
        foreach(pair insts
            hits = CwbPick(names 'CwbPlain car(pair) cadr(pair))
            unless(hits
                unless(near near = CwbTable(parts 'CwbLoose))
                hits = CwbPick(near 'CwbLoose car(pair) cadr(pair)))
            answer = cons(list(car(pair) hits mapcar('car hits)) answer))
        near = nil
        when(nets names = CwbTable(cv~>nets 'CwbPlain))
        foreach(word nets
            hits = CwbPickNet(names 'CwbPlain word)
            unless(hits
                unless(near near = CwbTable(cv~>nets 'CwbLoose))
                hits = CwbPickNet(near 'CwbLoose word))
            figs = nil
            foreach(hit hits figs = append(car(hit)~>figs figs))
            answer = cons(list(word hits figs) answer))
        reverse(answer))
)

; ---------------------------------------------------------------- what can fail

; Once the schematic is open, nothing that goes wrong after it may spoil the
; jump: versions of Virtuoso differ. The first error is a part of the answer.
CwbTrouble = nil
procedure(CwbTry(name args)
    let((done)
        done = errset(apply(name args))
        unless(done || CwbTrouble
            CwbTrouble = sprintf(nil "%L" errset.errset))
        car(done))
)

; The same in words, for the user: ("load" 0 t nil ("*Error* load: no file"))
; is load: no file. OTHER is what is said when there is no error.
procedure(CwbWhy(other)
    if(CwbTrouble
        buildString(parseString(
            or(substring(or(index(CwbTrouble "*Error*") "") 9) CwbTrouble)
            "\"()") "")
        other)
)

; What is selected in a window. The function takes the window, or, should it be
; so in another version, the cell view.
procedure(CwbSelected(win)
    car(or(errset(geGetSelSet(win)) errset(geGetSelSet(win~>cellView))))
)

; ---------------------------------------------------------------- windows

; The box around figures.
procedure(CwbBox(figs)
    let((box x1 y1 x2 y2)
        foreach(fig figs
            box = fig~>bBox
            when(box
                x1 = if(x1 min(x1 caar(box)) caar(box))
                y1 = if(y1 min(y1 cadar(box)) cadar(box))
                x2 = if(x2 max(x2 caadr(box)) caadr(box))
                y2 = if(y2 max(y2 cadadr(box)) cadadr(box))))
        when(x1 list(list(x1 y1) list(x2 y2))))
)

; Is the box on the screen already, and large enough to be seen? Then the view
; stays as it is: it should not jump at every click.
procedure(CwbSeen(win box)
    let((view size)
        view = car(errset(hiGetViewBBox(win)))
        size = max(0.25 caadr(box) - caar(box) cadadr(box) - cadar(box))
        and(view
            caar(view) <= caar(box)
            cadar(view) <= cadar(box)
            caadr(view) >= caadr(box)
            cadadr(view) >= cadadr(box)
            caadr(view) - caar(view) < 25 * size))
)

; Select and zoom. A new window forgets a zoom until it has been drawn, so
; this runs a second time when Virtuoso is idle again. The answer says how
; many figures the selection filter of Virtuoso kept out. The view is on the
; devices, if there are any: a net can go through the whole schematic.
procedure(CwbShow()
    let((win figs box room (kept 0))
        win = car(CwbNow)
        figs = caddr(CwbNow)
        when(win && memq(win hiGetWindowList()) && win~>cellView == cadr(CwbNow)
            errset(hiSetCurrentWindow(win))
            unless(errset(geDeselectAll(win))
                CwbTry('geDeselectAllFig list(win~>cellView)))
            foreach(fig figs
                unless(CwbTry('geSelectFig list(fig)) kept = kept + 1))
            box = CwbBox(or(setof(fig figs
                stringp(fig~>cellName) && fig~>purpose != "pin") figs))
            when(box && !CwbSeen(win box)
                room = max(1.5 0.15 * (caadr(box) - caar(box))
                    0.15 * (cadadr(box) - cadar(box)))
                CwbTry('hiZoomIn list(win list(
                    list(caar(box) - room cadar(box) - room)
                    list(caadr(box) + room cadadr(box) + room)))))
            kept))
)

; The window that shows a cell view already; the current one if it does.
procedure(CwbWindow(lib cell view)
    let((wins now)
        wins = setof(win hiGetWindowList()
            let(((cv win~>cellView))
                cv && cv~>libName == lib && cv~>cellName == cell
                    && cv~>viewName == view))
        now = hiGetCurrentWindow()
        if(memq(now wins) now car(wins)))
)

; The cell view in memory, or nil.
procedure(CwbHeld(lib cell view)
    car(setof(open dbGetOpenCellViews()
        open~>libName == lib && open~>cellName == cell
            && open~>viewName == view))
)

; ---------------------------------------------------------------- libraries

; What a cell view is ("schematic" for a schematic), or nil if it is not there.
procedure(CwbKind(lib cell view)
    let((file)
        when(lib != "" && ddGetObj(lib cell view)
            file = ddGetObj(lib cell view "*")
            or(when(file car(errset(ddMapGetFileViewType(file)))) "schematic")))
)

; The libraries of this Virtuoso that have such a cell view.
procedure(CwbElsewhere(cell view)
    let((libs)
        foreach(lib ddGetLibList()
            when(ddGetObj(lib~>name cell view)
                libs = cons(lib~>name libs)))
        sort(libs 'alphalessp))
)

; When the schematic was saved: seconds since 1970, or nil.
procedure(CwbSaved(lib cell view)
    let((file)
        file = ddGetObj(lib cell view "*")
        when(file car(errset(fileTimeModified(file~>readPath)))))
)

; Why there is no such schematic, and where else there is one.
procedure(CwbAbsent(kind lib cell view)
    list(
        list("state" "absent")
        list("what" cond(
            (kind kind)
            (lib == "" || !ddGetObj(lib) "library")
            (!ddGetObj(lib cell) "cell")
            (t "view")))
        list("libs" CwbElsewhere(cell view))
        list("views" let(((dd lib != "" && ddGetObj(lib cell)))
            when(dd dd~>views~>name))))
)

; ---------------------------------------------------------------- the jump

; The window with a cell view, in front of the others: (window, is it new).
procedure(CwbFront(lib cell view)
    let((win held)
        win = CwbWindow(lib cell view)
        if(win then
            errset(when(hiGetWindowIconifyState(win) hiDeiconifyWindow(win)))
            CwbTry('hiRaiseWindow list(win))
            list(win nil)
        else
            ; another mode than in memory would raise a dialog
            held = CwbHeld(lib cell view)
            win = geOpen(?lib lib ?cell cell ?view view
                ?viewType "schematic"
                ?mode if(held && held~>mode != "r" "a" "r"))
            list(or(CwbWindow(lib cell view) win) t)))
)

; Select figures in it. A new window needs that a second time.
procedure(CwbPoint(win cv figs new)
    CwbNow = list(win cv figs)
    when(figs
        let(((kept CwbTry('CwbShow nil)))
            when(new unless(errset(hiEnqueueCmd("CwbShow()"))
                errset(hiRegTimer("CwbShow()" 2))))
            when(kept && kept > 0 kept)))
)

; Show a cell view, select the instances and nets named as in the netlist.
;   lib     "" when the netlist does not say it: the answer has the libraries
;           with such a cell view
;   insts   '(("xm0" "nch_mac") ...)   first word of the line, cell or model
;   nets    '("out_0" ...)
; The answer is a list of (word value).
procedure(CwbJump(lib cell view insts nets)
    let((kind win new cv figs found several missing kept)
        kind = CwbKind(lib cell view)
        if(kind != "schematic" then
            ; geOpen would raise a dialog here, and that holds all of Virtuoso
            CwbAbsent(kind lib cell view)
        else
            CwbTrouble = nil
            win = CwbFront(lib cell view)
            new = cadr(win)
            win = car(win)
            cv = when(win win~>cellView)
            foreach(one when(cv CwbTry('CwbFind list(cv insts nets)))
                if(cadr(one) then
                    found = cons(list(car(one) cadr(car(cadr(one)))
                        car(car(cadr(one)))~>name) found)
                    when(length(cadr(one)) > 1
                        several = append(several mapcar('cadr cadr(one))))
                    figs = append(caddr(one) figs)
                else
                    missing = cons(car(one) missing)))
            kept = CwbPoint(win cv figs new)
            if(cv then
                list(
                    list("state" "shown")
                    list("new" new)
                    list("mode" cv~>mode)
                    list("found" reverse(found))
                    list("several" several)
                    list("missing" reverse(missing))
                    list("kept" kept)
                    list("trouble" CwbTrouble)
                    list("edited" if(cv~>modifiedButNotSaved t nil))
                    list("saved" CwbSaved(lib cell view)))
            else
                list(list("state" "failed")))))
)

; ---------------------------------------------------------------- the way back

; The symbol of a supply, as vdd of analogLib, is no device: it only gives a net
; the name of its pin, vdd!. This is that name, in a list; else nil.
procedure(CwbSupply(inst)
    let((pins)
        pins = inst~>master~>terminals~>name
        when(pins && !setof(pin pins !index(pin "!")) pins))
)

; What a figure is in words of the netlist: ("insts" names) or ("nets" names).
procedure(CwbMeans(fig)
    cond(
        (fig~>purpose == "pin"          ; a pin of the schematic is a net
            list("nets" CwbMembers(fig~>pin~>net~>name)))
        (stringp(fig~>cellName) && stringp(fig~>name)
            if(CwbSupply(fig) list("nets" CwbSupply(fig))
                list("insts" CwbMembers(fig~>name))))
        (fig~>inst                      ; a pin of a device
            list("insts" CwbMembers(fig~>inst~>name)))
        (fig~>net
            list("nets" CwbMembers(fig~>net~>name))))
)

; Is each of these instances of the cell in which the next one is, and the
; last one of CV? STEPS is a list of (instance, number of its member).
procedure(CwbLeads(steps cv)
    let((inst to)
        inst = caar(steps)
        to = if(cdr(steps) caadr(steps)~>cellView cv)
        and(inst
            inst~>libName == to~>libName
            inst~>cellName == to~>cellName
            or(!cdr(steps) CwbLeads(cdr(steps) cv))))
)

; The way on which somebody has gone down to CV in its window: for each step
; (lib cell view name), the schematic and the instance in it. nil at the top.
procedure(CwbWay(win cv)
    let((steps)
        steps = foreach(mapcar step geGetHierMemInst(win)
            if(listp(step) step list(step 0)))
        unless(CwbLeads(steps cv) steps = reverse(steps))
        when(CwbLeads(steps cv)
            foreach(mapcar step steps
                let(((of car(step)~>cellView)
                        (names CwbMembers(car(step)~>name)))
                    list(of~>libName of~>cellName of~>viewName
                        CwbPlain(or(nth(cadr(step) names) car(names))))))))
)

; The schematic in which somebody works in this window. One that is edited in
; its place is inside of the one that the window was opened for.
procedure(CwbInside(win)
    when(win~>cellView
        or(car(errset(geGetEditCellView(win))) win~>cellView))
)

; Names of the schematic as the netlist has them, each once: two pins of a
; device can be selected, or all wires of a net.
procedure(CwbOnce(all)
    let((seen names)
        seen = makeTable("CwbSeen" nil)
        foreach(name all
            name = CwbPlain(name)
            unless(seen[name]
                seen[name] = t
                names = cons(name names)))
        reverse(names))
)

; Which schematic is in front in Virtuoso and what is selected in it, in the
; words of the netlist.
procedure(CwbHere()
    let((win cv others one insts nets)
        win = hiGetCurrentWindow()
        cv = when(win CwbInside(win))
        unless(cv                          ; the CIW is in front, for example
            others = setof(one hiGetWindowList()
                one~>cellView && CwbSelected(one))
            when(length(others) == 1
                win = car(others)
                cv = CwbInside(win)))
        when(cv
            foreach(fig CwbSelected(win)
                one = car(errset(CwbMeans(fig)))
                foreach(name cadr(one)
                    if(car(one) == "insts" then
                        insts = cons(name insts)
                    else
                        nets = cons(name nets))))
            list(
                list("lib" cv~>libName)
                list("cell" cv~>cellName)
                list("view" cv~>viewName)
                list("way" car(errset(CwbWay(win cv))))
                list("insts" CwbOnce(reverse(insts)))
                list("nets" CwbOnce(reverse(nets))))))
)

; ---------------------------------------------------------------- the entry in a menu, the button

; These stay when a newer version of the definitions is loaded.
;   CwbPosts    the programs that want to be told, the one that was here last
;               first: the file that each of them reads, or "" for one on another
;               machine, which comes to ask
;   CwbWish     what the user has asked for last, and nobody has shown yet
;   CwbSent     the files that have it
;   CwbCount    how often something was asked for
;   CwbFilled   (menu name) of entries in menus that do not tell what they have
;   CwbHooked   does Virtuoso report new windows?
;   CwbTold     what the user was told of the entry and the button
;   CwbBars     (window toolbar) of the windows that have the button
;   CwbStart    how a program is started, as a line for the shell, or nil
;   CwbStarted  for which of the wishes it was started
unless(boundp('CwbPosts)
    CwbPosts = CwbWish = CwbSent = CwbFilled = CwbHooked = CwbTold = nil
    CwbCount = 0)
unless(boundp('CwbBars)
    ; (version 6 did not have the button: it kept the menus alone, and one word)
    CwbFilled = foreach(mapcar menu CwbFilled list(menu 'CwbItem))
    CwbBars = CwbStart = CwbStarted = CwbTold = nil)

; For the user: in the main window of Virtuoso, and in a box that holds
; nothing up.
procedure(CwbTell(text)
    printf("Circuit Workbench: %s\n" text)
    errset(hiDisplayAppDBox(?name 'CwbNote ?dboxBanner "Circuit Workbench"
        ?dboxText text ?dialogStyle 'modeless ?buttonLayout 'Close))
    nil
)

; In the main window alone, and once.
procedure(CwbNews(text)
    unless(member(text CwbTold)
        CwbTold = cons(text CwbTold)
        printf("Circuit Workbench: %s\n" text))
)

procedure(CwbHas(menu name)
    member(list(menu name) CwbFilled) || setof(item hiGetMenuItems(menu)
        item == name || car(errset(item->_name)) == name)
)

; An entry of ours, at the end of a menu, once.
procedure(CwbFill(menu name text call)
    unless(CwbHas(menu name)
        hiInsertMenuItem(menu
            hiCreateMenuItem(?name name ?itemText text ?callback call)
            length(hiGetMenuItems(menu)))
        unless(CwbHas(menu name)
            CwbFilled = cons(list(menu name) CwbFilled)))
)

; The entry in all menus of a right click in a schematic, whether it is open
; for reading or can be changed: "there", "failed", or "later", when the menus
; are not made yet. Virtuoso makes them for the first schematic. A click beside
; all devices and wires is about the schematic as a whole: its menu has what the
; button does, too.
procedure(CwbOffer()
    let((menu state (count 0))
        foreach(get '(schGetPopUpMenu schGetViewPopUpMenu)
            when(isCallable(get)
                foreach(kind '("instance" "instPin" "schPin" "wire" "label"
                        "schMultiple" "schNone" "schStandard")
                    menu = car(errset(apply(get list(kind))))
                    when(menu && hiIsMenu(menu)
                        CwbTry('CwbFill list(menu 'CwbItem
                            "Show in Circuit Workbench" "CwbSend()"))
                        when(member(kind '("schNone" "schStandard"))
                            CwbTry('CwbFill list(menu 'CwbNetlistItem
                                "HSPICE Netlist in Circuit Workbench"
                                "CwbNetlist()")))
                        when(CwbHas(menu 'CwbItem) count = count + 1)))))
        state = cond(
            (count > 0 "there")
            (setof(win hiGetWindowList()
                win~>cellView~>cellViewType == "schematic") "failed")
            (t "later"))
        when(state == "there" CwbNews(strcat("a right click in a schematic has "
            "the entry \"Show in Circuit Workbench\".")))
        when(state == "failed" CwbNews(strcat("a right click in a schematic "
            "could not get its entry. " CwbWhy(""))))
        state)
)

; The button, in the toolbar of a window.
procedure(CwbBar(win)
    let((bar)
        bar = hiCreateToolbar(?name 'CwbToolbar ?title "Circuit Workbench"
            ?toolButtonStyle 'textOnly
            ?items list(hiCreateAction(?name 'CwbNetlistAction
                ?iconText "HSPICE Netlist"
                ?toolTip strcat("Write the HSPICE netlist of this design, "
                    "and open it in Circuit Workbench")
                ?callback "CwbNetlist()")))
        unless(bar && hiPlaceToolbar(win bar 'top)
            error("hiPlaceToolbar: Virtuoso does not take the toolbar"))
        CwbBars = cons(list(win bar) CwbBars))
)

; The button in all windows with a schematic, and in the NEW one: "there",
; "failed", or "later", when there is no such window. Virtuoso reports a window
; again each time that somebody goes down in it. So it is noted here which ones
; have the button: what Virtuoso tells of toolbars does not name all of them.
procedure(CwbButton(new)
    let((wins state)
        CwbBars = setof(one CwbBars memq(car(one) hiGetWindowList()))
        wins = setof(win hiGetWindowList()
            win~>cellView~>cellViewType == "schematic")
        when(new && !memq(new wins) wins = cons(new wins))
        foreach(win wins
            unless(assoc(win CwbBars) CwbTry('CwbBar list(win))))
        state = cond(
            (!wins "later")
            (setof(win wins !assoc(win CwbBars)) "failed")
            (t "there"))
        when(state == "there" CwbNews(strcat("the toolbar of a schematic has "
            "the button \"HSPICE Netlist\".")))
        when(state == "failed" CwbNews(strcat("the toolbar of a schematic "
            "could not get its button. " CwbWhy(""))))
        state)
)

; Virtuoso calls this for each new window with a schematic.
procedure(CwbOpened(args)
    CwbTrouble = nil
    CwbTry('CwbOffer nil)
    CwbTrouble = nil
    CwbTry('CwbButton list(car(errset(args->window))))
    t
)

; The program that reads the file POST was here ("": see above).
procedure(CwbCame(post)
    CwbPosts = cons(post setof(one CwbPosts one != post))
)

; The entry and the button, for that program.
procedure(CwbMenu(post)
    let((state button trouble)
        CwbCame(post)
        CwbTrouble = nil
        unless(CwbHooked
            CwbTry('deRegUserTriggers list("schematic" nil nil 'CwbOpened))
            CwbHooked = !CwbTrouble)
        state = CwbTry('CwbOffer nil)
        trouble = CwbTrouble
        CwbTrouble = nil
        button = CwbTry('CwbButton list(nil))
        list(
            list("state" or(state "failed"))
            list("trouble" trouble)
            list("button" or(button "failed"))
            list("buttonTrouble" CwbTrouble)))
)

; The same for a program that can be started here, with the line START for the
; shell. That is done when a netlist was written and no program is there. "": it
; cannot, or it is on another machine.
procedure(CwbEnter(post start)
    when(start != "" CwbStart = start)
    CwbMenu(post)
)

; ---------------------------------------------------------------- the programs are told

; A value in a file, written as the bridge writes one.
procedure(CwbWrite(file value)
    let((port)
        port = outfile(file "w")
        when(port
            fprintf(port "%L\n" value)
            close(port)
            t))
)

; What the user wants to see goes to all programs. nil: there is no way to one.
; One on another machine comes to ask when its window is in front: it has five
; minutes for that. A program can get the same wish in two ways, or twice: it
; knows that by the number and the time.
procedure(CwbSpread(wish)
    CwbCount = CwbCount + 1
    CwbWish = append(list(list("count" CwbCount) list("asked" getCurrentTime()))
        wish)
    CwbSent = setof(file CwbPosts
        file != "" && CwbTry('CwbWrite list(file CwbWish)))
    when(CwbSent hiRegTimer(sprintf(nil "CwbOver(%d)" CwbCount) 50))
    when(CwbIsFar()
        printf("Circuit Workbench: click into its window now.\n")
        hiRegTimer(sprintf(nil "CwbOver(%d)" CwbCount) 3000))
    CwbSent || member("" CwbPosts)
)

; What the entry does: the programs are told what is selected.
procedure(CwbSend()
    let((wish)
        CwbTrouble = nil
        wish = CwbTry('CwbHere nil)
        cond(
            (!wish
                CwbTell(strcat("There is no schematic in this window. "
                    CwbWhy(""))))
            (!CwbSpread(wish)
                CwbTell(strcat("What is selected could not be written into a "
                    "file. " CwbWhy(""))))))
)

; Somebody has read a file: who does that takes it away.
procedure(CwbIsRead()
    setof(file CwbSent !isFile(file))
)

; Nobody needs the files any more.
procedure(CwbUnsend()
    foreach(file CwbSent when(isFile(file) errset(deleteFile(file))))
    CwbSent = nil
)

; Is the program that was here last on another machine? How long ago that was
; tells nothing, because the user can be at work in Virtuoso for hours: it is gone
; when it does not come for what was asked for (CwbOver).
procedure(CwbIsFar()
    car(CwbPosts) == ""
)

; What nobody has come for after five seconds is not wanted any more. For a
; netlist a program is started here, and has a minute to come up and read it. If
; one on another machine was here last, only the files are taken away then, and it
; has the rest of the five minutes. When it does not come it is not the first any
; more.
procedure(CwbOver(count)
    let((netlist)
        netlist = cadr(assoc("netlist" CwbWish))
        when(count == CwbCount && CwbWish
            cond(
                (CwbIsRead()
                    CwbUnsend()
                    CwbWish = nil)
                (CwbSent && netlist && CwbStart && CwbStarted != count
                        && !CwbIsFar()
                    CwbStarted = count
                    system(CwbStart)
                    hiRegTimer(sprintf(nil "CwbOver(%d)" count) 600))
                (CwbSent && CwbIsFar() CwbUnsend())
                (t
                    CwbUnsend()
                    CwbWish = nil
                    when(CwbIsFar()
                        CwbPosts = append(cdr(CwbPosts) list("")))
                    CwbTell(if(netlist
                        strcat("No answer. Is the program open? The netlist is "
                            netlist)
                        strcat("No answer. Open the netlist that has this "
                            "schematic there, and try again. The button \"HSPICE "
                            "Netlist\" in the toolbar writes one.")))))))
)

; For a program on another machine: what the user has asked for. It stays here
; until that program says that it has it, with the number of it (CwbTaken): while
; Virtuoso is at work, nobody may wait for the answer any more.
procedure(CwbTake()
    CwbCame("")
    unless(CwbIsRead() CwbWish)
)
procedure(CwbTaken(count)
    when(count == CwbCount
        CwbUnsend()
        CwbWish = nil)
    nil
)

; ---------------------------------------------------------------- the netlist

; A question that the user has to answer before anything goes on.
procedure(CwbAsk(text)
    hiDisplayAppDBox(?name 'CwbQuestion ?dboxBanner "Circuit Workbench"
        ?dboxText text ?dialogStyle 'modal ?buttonLayout 'YesNo)
)

; Is what the schematic connects worked out from its wires as they are now?
procedure(CwbIsChecked(cv)
    let((is)
        is = errset(dbIsConnCurrent(cv))
        if(is if(car(is) t nil) t))
)

; Check a schematic, and save it if the check finds no error: ("saved"),
; ("errors" how many) or ("failed").
procedure(CwbCheckAndSave(cv)
    let((checked)
        checked = schCheck(cv)
        cond(
            (car(checked) && car(checked) > 0 list("errors" car(checked)))
            (dbSave(cv) list("saved"))
            (t list("failed"))))
)

; Of these open schematics, those that a design uses, at whatever depth. Its
; cells are looked at from the top '(lib cell view) down, each once, until all
; of them are found.
procedure(CwbUsed(top open)
    let((seen views todo one held cv cell used)
        seen = makeTable("CwbSeen" nil)
        foreach(view append(list(caddr(top) "schematic") open~>viewName)
            unless(member(view views) views = cons(view views)))
        todo = list(top)
        while(todo && length(used) < length(open)
            one = car(todo)
            todo = cdr(todo)
            held = apply('CwbHeld one)
            when(memq(held open) used = cons(held used))
            cv = or(held car(errset(
                dbOpenCellViewByType(car(one) cadr(one) caddr(one) nil "r"))))
            foreach(inst cv~>instances
                cell = list(inst~>libName inst~>cellName)
                unless(seen[cell]
                    seen[cell] = t
                    foreach(view views
                        when(ddGetObj(car(cell) cadr(cell) view)
                            todo = cons(append(cell list(view)) todo)))))
            when(cv && !held dbClose(cv)))
        used)
)

; Is the design '(lib cell view) checked and saved as it is now? The netlister
; does not take others. The user is asked whether that should be done.
; nil: there will be no netlist, and the user knows why.
procedure(CwbReady(top)
    let((open is (ready t))
        open = setof(cv dbGetOpenCellViews()
            cv~>cellViewType == "schematic" && cv~>mode != "r"
                && (cv~>modifiedButNotSaved || !CwbIsChecked(cv)))
        when(open open = CwbUsed(top open))
        when(open
            ready = CwbAsk(strcat(
                buildString(sort(open~>cellName 'alphalessp) ", ")
                if(cdr(open) " have" " has") " changes that are not checked "
                "and saved. Check and save, and then write the netlist?")))
        foreach(cv open
            when(ready
                is = CwbTry('CwbCheckAndSave list(cv))
                unless(car(is) == "saved"
                    ready = CwbTell(if(car(is) == "errors"
                        sprintf(nil strcat("%s is not saved, and there is no "
                            "netlist: the check finds errors in it (%d).")
                            cv~>cellName cadr(is))
                        strcat(cv~>cellName " could not be saved, so there is "
                            "no netlist. " CwbWhy("")))))))
        ready)
)

; The folder for the netlists of a library: beside those of the simulations. It
; is made if it is not there.
procedure(CwbFolder(lib)
    let((folder (path ""))
        folder = car(errset(envGetVal("asimenv.startup" "projectDir")))
        unless(stringp(folder) && folder != "" folder = "~/simulation")
        foreach(part parseString(strcat(simplifyFilename(folder t)
                "/circuit-workbench/" lib) "/")
            path = strcat(path "/" part)
            unless(isDir(path) createDir(path)))
        path)
)

; The design variables of a schematic, ((name value) ...): those of ADE, if it
; is open for this design, or else those that are stored with the cell.
procedure(CwbVariables(cv)
    let((session top all)
        session = car(errset(asiGetCurrentSession()))
        top = when(session car(errset(asiGetTopCellView(session))))
        when(top && top~>libName == cv~>libName && top~>cellName == cv~>cellName
            all = car(errset(asiGetDesignVarList(session))))
        or(all
            car(errset(artGetCellViewDesignVarList(cv)))
            car(errset(ddGetObj(cv~>libName cv~>cellName)~>designVarList))))
)

; hspiceD writes the netlist of a design into a folder, as a script of OCEAN
; has it done. ADE and its folders are left alone. The answer is the name of the
; file, or nil.
procedure(CwbWriteNetlist(lib cell view folder)
    let((held cv vars pins file was before made)
        held = CwbHeld(lib cell view)
        cv = or(held dbOpenCellViewByType(lib cell view nil "r"))
        vars = CwbVariables(cv)
        pins = cv~>terminals
        unless(held dbClose(cv))
        ; (an older one would look as if it had been written now)
        file = strcat(folder "/" cell "/hspiceD/" view "/netlist/input.ckt")
        when(isFile(file) deleteFile(file))
        was = car(errset(envGetVal("asimenv.startup" "projectDir")))
        before = car(errset(simulator()))
        unwindProtect(
            progn(
                ; (where it writes is looked up when the simulator is chosen)
                envSetVal("asimenv.startup" "projectDir" 'string folder)
                simulator('hspiceD)
                design(lib cell view "r")
                ; A cell with pins is written as a .subckt, so that it has them
                ; in the netlist. (Older versions do not know that)
                when(pins errset(envOption('setTopLevelAsSubckt t)))
                foreach(one vars
                    when(cadr(one) && cadr(one) != ""
                        desVar(car(one) cadr(one))))
                made = createNetlist(?recreateAll t ?display nil))
            progn(
                when(was errset(
                    envSetVal("asimenv.startup" "projectDir" 'string was)))
                ; (this gives the licence back, too)
                if(before errset(simulator(before)) errset(ocnCloseSession()))))
        cond(
            (stringp(made) && isFile(made) made)
            (isFile(file) file)))
)

; The netlist of a design '(lib cell view), and the wish to see it: all that a
; program needs to open it. nil: there is none, and the user knows why.
procedure(CwbNetlistOf(top)
    let((folder file)
        CwbTrouble = nil
        printf("Circuit Workbench: hspiceD writes the netlist of %s ...\n"
            cadr(top))
        folder = CwbTry('CwbFolder list(car(top)))
        file = when(folder CwbTry('CwbWriteNetlist
            list(car(top) cadr(top) caddr(top) folder)))
        if(file then
            printf("Circuit Workbench: it is %s\n" file)
            list(
                list("top" top)
                list("netlist" file)
                list("folder" folder)
                list("time" car(errset(fileTimeModified(file))))
                list("size" car(errset(fileLength(file)))))
        else
            CwbTell(strcat("There is no netlist of " cadr(top) ". "
                CwbWhy("The main window of Virtuoso says why.")))))
)

; What the button does: hspiceD writes the netlist of the design in this window,
; from the schematic with which it was opened, and the programs are told of it.
; One of them opens it, at the schematic that is in front here.
procedure(CwbNetlist()
    let((wish way top netlist)
        CwbTrouble = nil
        wish = CwbTry('CwbHere nil)
        way = cadr(assoc("way" wish))
        top = if(way
            foreach(mapcar k '(0 1 2) nth(k car(way)))
            foreach(mapcar word '("lib" "cell" "view") cadr(assoc(word wish))))
        if(!wish || apply('CwbKind top) != "schematic" then
            CwbTell(strcat("There is no schematic in this window. " CwbWhy("")))
        else
            netlist = when(CwbReady(top) CwbNetlistOf(top))
            when(netlist && !CwbSpread(append(wish netlist))
                CwbTell(strcat("No program could be told of the netlist. It is "
                    cadr(assoc("netlist" netlist)))))))
)

; A part of a netlist, for a program on another machine: the lines from this
; byte on, about SIZE bytes, and where the next ones begin. The time tells
; whether it is still the same netlist.
procedure(CwbPart(file from size)
    let((port line lines (have 0) next)
        port = infile(file)
        fileSeek(port from 0)
        while(have < size && gets(line port)
            lines = cons(line lines)
            have = have + strlen(line))
        next = fileTell(port)
        close(port)
        list(
            list("text" buildString(reverse(lines) ""))
            list("next" when(lines next))
            list("time" car(errset(fileTimeModified(file))))))
)

; ---------------------------------------------------------------- a schematic in numbers

; A place in whole units of the database: so nothing is rounded on the way.
CwbUnit = 160.0
procedure(CwbAt(point)
    list(round(car(point) * CwbUnit) round(cadr(point) * CwbUnit))
)
procedure(CwbCorners(box)
    list(CwbAt(car(box)) CwbAt(cadr(box)))
)
procedure(CwbPlace(at)
    list(car(at) / CwbUnit cadr(at) / CwbUnit)
)

; The pins of a symbol: (name net box ...). A wire meets the pin in its boxes.
;   nets        the net of each pin, or nil
;   transform   where the device is, or nil: as in the symbol
procedure(CwbPins(master nets transform)
    let((box)
        foreach(mapcar term master~>terminals
            cons(term~>name cons(when(nets nets[term~>name])
                foreach(mapcar pin setof(one term~>pins car(one~>figs))
                    box = car(pin~>figs)~>bBox
                    CwbCorners(if(transform dbTransformBBox(box transform) box)))))))
)

; The box in which a symbol is drawn, without the texts beside it: the one that
; selects the device in a schematic.
procedure(CwbBody(master)
    let((shape)
        shape = car(setof(one master~>shapes one~>layerName == "instance"))
        if(shape shape~>bBox master~>bBox))
)

; A device: (name lib cell view place orientation number box body pins action).
; The action is what the designer has told the netlisters, "ignore" for example.
procedure(CwbDevice(inst)
    let((nets)
        nets = makeTable("CwbNets" nil)
        foreach(term inst~>instTerms
            nets[term~>name] = term~>net~>name)
        list(inst~>name inst~>libName inst~>cellName inst~>viewName
            CwbAt(inst~>xy) inst~>orient or(inst~>numInst 1)
            CwbCorners(inst~>bBox)
            when(inst~>master CwbCorners(dbTransformBBox(
                CwbBody(inst~>master) inst~>transform)))
            CwbPins(inst~>master nets inst~>transform)
            car(setof(one inst~>prop one~>name == "nlAction"))~>value))
)

; A pin of the schematic itself: (name net number box ...).
procedure(CwbPort(term)
    let((boxes)
        foreach(pin term~>pins
            foreach(fig pin~>figs
                if(fig~>master then
                    foreach(one CwbPins(fig~>master nil fig~>transform)
                        boxes = append(cddr(one) boxes))
                else
                    boxes = cons(CwbCorners(fig~>bBox) boxes))))
        cons(term~>name cons(term~>net~>name cons(or(term~>numBits 1) boxes))))
)

; Wires (points net wide), labels (text place justification orientation
; height wire), the number of the wire counted from 0, and dots (box).
procedure(CwbDrawing(cv)
    let((numbers wires labels dots (count 0))
        numbers = makeTable("CwbNumbers" nil)
        foreach(shape cv~>shapes
            when(shape~>layerName == "wire"
                cond(
                    (member(shape~>objType '("line" "path"))
                        numbers[shape] = count
                        count = count + 1
                        wires = cons(list(mapcar('CwbAt shape~>points)
                            shape~>net~>name
                            if(shape~>objType == "path" t nil)) wires))
                    (shape~>objType == "label"
                        labels = cons(shape labels))
                    (shape~>objType != "textDisplay"
                        dots = cons(CwbCorners(shape~>bBox) dots)))))
        list(
            list("wires" reverse(wires))
            list("labels" foreach(mapcar label labels
                list(label~>theLabel CwbAt(label~>xy) label~>justify
                    label~>orient label~>height
                    when(label~>parent numbers[label~>parent]))))
            list("dots" dots)
            list("ports" mapcar('CwbPort cv~>terminals))))
)

; By which rules the netlister SIM writes the devices of a cell.
procedure(CwbRules(cell sim)
    when(cell && cell~>simInfo get(cell~>simInfo sim))
)

; The form of a device: its parameters (name value type locked), and what the
; netlister makes of them.
procedure(CwbForm(cdf cell sim)
    let((rules)
        rules = CwbRules(cell sim)
        list(
            foreach(mapcar param cdf~>parameters
                list(param~>name param~>value param~>paramType
                    param~>editable == "nil"))
            list(rules~>propMapping rules~>termOrder)))
)
procedure(CwbCell(lib cell)
    let((dd)
        dd = ddGetObj(lib cell)
        when(dd cdfGetCellCDF(dd)))
)

; In which order the netlister writes the pins, for the cell of each device:
; (lib cell order).
procedure(CwbOrders(insts sim)
    let((seen key orders)
        seen = makeTable("CwbSeen" nil)
        foreach(inst insts
            key = strcat(inst~>libName "/" inst~>cellName)
            unless(seen[key]
                seen[key] = t
                orders = cons(list(inst~>libName inst~>cellName
                    CwbRules(CwbCell(inst~>libName inst~>cellName) sim)
                        ~>termOrder) orders)))
        orders)
)

; Who has a file open to change it, as Virtuoso notes it beside the file.
procedure(CwbLock(file)
    let((port line text)
        port = when(isFile(strcat(file ".cdslck")) infile(strcat(file ".cdslck")))
        when(port
            text = ""
            while(gets(line port) text = strcat(text line))
            close(port))
        text)
)

; A schematic that this program has changed, while that is not saved:
; (lib cell view, the mode that it had before, when it was saved the last time).
CwbOurs = nil
; Its entry, or nil. Once the designer has saved it in Virtuoso itself our change
; is not open any more: what is not saved after that is their own work.
procedure(CwbIsOurs(lib cell view)
    let((ours)
        ours = car(setof(one CwbOurs
            car(one) == lib && cadr(one) == cell && caddr(one) == view))
        when(ours && nth(4 ours) == CwbSaved(lib cell view) ours))
)
procedure(CwbForget(lib cell view)
    CwbOurs = setof(one CwbOurs
        car(one) != lib || cadr(one) != cell || caddr(one) != view)
)

; A schematic as it is, for somebody who wants to change it. It stays as it is,
; and no window is opened.
;   insts    '(("xm0" "nch_mac") ...)   as in CwbJump
;   formed   '("xm0" ...)               whose forms are asked for
;   all      all devices with their pins, and the drawing
;   sim      the netlister that has written the netlist, 'hspiceD or 'auCdl
procedure(CwbRead(lib cell view insts formed all sim)
    let((kind held cv file found parts forms)
        kind = CwbKind(lib cell view)
        held = CwbHeld(lib cell view)
        cv = when(kind == "schematic"
            or(held dbOpenCellViewByType(lib cell view nil "r")))
        cond(
            (kind != "schematic" CwbAbsent(kind lib cell view))
            (!cv list(list("state" "failed")))
            (t
                unwindProtect(
                    progn(
                        CwbUnit = float(or(cv~>DBUPerUU 160))
                        found = CwbFind(cv insts nil)
                        foreach(one found
                            foreach(hit cadr(one)
                                unless(memq(car(hit) parts)
                                    parts = cons(car(hit) parts)
                                    when(member(car(one) formed)
                                        forms = cons(list(car(hit)~>name
                                            CwbForm(
                                                cdfGetInstCDF(car(hit))
                                                CwbCell(car(hit)~>libName
                                                    car(hit)~>cellName)
                                                sim)) forms)))))
                        when(all parts = CwbParts(cv))
                        file = ddGetObj(lib cell view "*")~>readPath
                        append(
                            list(
                                list("state" "read")
                                list("unit" CwbUnit)
                                list("mode" when(held held~>mode))
                                list("edited" if(cv~>modifiedButNotSaved t nil))
                                list("ours" if(CwbIsOurs(lib cell view) t nil))
                                list("saved" CwbSaved(lib cell view))
                                list("current" CwbIsChecked(cv))
                                list("writable" isWritable(file) == t)
                                list("lock" unless(held && held~>mode != "r"
                                    CwbLock(file)))
                                list("saved" CwbSaved(lib cell view))
                                list("found" foreach(mapcar one found
                                    list(car(one) foreach(mapcar hit cadr(one)
                                        list(car(hit)~>name cadr(hit))))))
                                list("parts" mapcar('CwbDevice parts))
                                list("orders" CwbOrders(parts sim))
                                list("forms" forms))
                            when(all CwbDrawing(cv))))
                    unless(held dbClose(cv))))))
)

; A symbol for a new device, by the name that a netlist has for it:
; (lib cell view box body pins form), or nil. Netlists are in lower case, so a name
; in other capitals fits too. Without a library all of them are searched.
procedure(CwbSymbol(lib name view sim)
    let((cell cv)
        if(lib != "" then
            cell = when(ddGetObj(lib)
                if(ddGetObj(lib name) name
                    car(setof(one ddGetObj(lib)~>cells~>name
                        lowerCase(one) == lowerCase(name)))))
            unless(cell && ddGetObj(lib cell view) cell = nil)
        else
            foreach(one ddGetLibList()
                foreach(word list(name upperCase(name))
                    when(!cell && ddGetObj(one~>name word view)
                        cell = word
                        lib = one~>name))))
        cv = when(cell dbOpenCellViewByType(lib cell view nil "r"))
        when(cv
            unwindProtect(
                progn(
                    CwbUnit = float(or(cv~>DBUPerUU 160))
                    list(lib cell view CwbCorners(cv~>bBox)
                        CwbCorners(CwbBody(cv)) CwbPins(cv nil nil)
                        CwbForm(CwbCell(lib cell) CwbCell(lib cell) sim)))
                dbClose(cv))))
)
; For each of '((lib name view) ...).
procedure(CwbSymbols(wanted sim)
    list(list("symbols" foreach(mapcar one wanted
        CwbSymbol(car(one) cadr(one) caddr(one) sim))))
)

; ---------------------------------------------------------------- a copy of a schematic

; How a schematic looks: where each device is and how its cell is drawn, the
; wires, the pins and all texts. It is only read for that. A copy is a list of
; records, because an answer can only be so long, and they stand in this order:
;   ("symbol" lib cell view box body words rules)
;       a cell as its symbol shows it, in places of its own. The next ones
;       belong to it. The first symbol is number 0. WORDS is what cdsParam(1),
;       cdsParam(2) ... stand for: (parameter, only its value?, usual value).
;       RULES are those of the netlister: (names of parameters, order of pins)
;   ("pin" name box ...)
;   ("shape" layer purpose type ...)            as CwbFigure tells it
;   ("port" name net number boxes (symbol place orientation) ...)
;       a pin of the schematic itself, and how its figures are drawn
;   ("device" name symbol place orientation number action nets values)
;       NETS has one for each pin of its symbol, and VALUES (parameter value)
;       of those that the texts of the symbol ask for
;   ("lost" name lib cell view place orientation number action box nets)
;       a device whose symbol cannot be found. NETS has (pin net)
;   ("wire" points net wide)
;   ("label" text place justification orientation height wire)
;       WIRE is the number of its wire, counted from 0
;   ("dot" box)
;   ("note" layer purpose type ...)             what is no part of the circuit

; A figure, so that it can be drawn again: (layer purpose type ...), or nil for
; one that nobody sees. The angles of an arc are in radians, counterclockwise.
procedure(CwbFigure(shape)
    let((type more)
        type = shape~>objType
        more = cond(
            (member(type '("line" "polygon"))
                list(mapcar('CwbAt shape~>points)))
            (type == "path"
                list(mapcar('CwbAt shape~>points) shape~>width))
            (member(type '("rect" "ellipse" "donut"))
                list(CwbCorners(shape~>bBox)))
            (type == "arc"
                list(CwbCorners(shape~>ellipseBBox)
                    shape~>startAngle shape~>stopAngle))
            (type == "label"
                list(shape~>theLabel CwbAt(shape~>xy) shape~>justify
                    shape~>orient shape~>height shape~>labelType))
            (type == "textDisplay"
                when(shape~>isVisible && stringp(shape~>text)
                    list(shape~>text CwbAt(shape~>xy) shape~>justify
                        shape~>orient shape~>height))))
        when(more append(list(shape~>layerName shape~>purpose type) more)))
)

; What cdsParam(1), cdsParam(2) ... stand for in the texts of a cell. Its form
; has that as a line of words, "-model w l": with a minus it is the value alone.
procedure(CwbLabelSet(cell)
    let((set)
        set = when(cell cell~>paramLabelSet)
        when(stringp(set)
            foreach(mapcar word parseString(set)
                let((name)
                    name = car(parseString(word "-"))
                    list(name substring(word 1 1) == "-"
                        when(name get(cell name)~>defValue))))))
)

; The parameters that a text like "w=[@w:%:200n]" asks for.
procedure(CwbAsked(text)
    foreach(mapcar piece setof(one parseString(text "[")
            substring(one 1 1) == "@")
        car(parseString(strcat(piece " ") "@:]|")))
)

; A cell: the parameters that its texts ask for, and then its records.
procedure(CwbLook(master sim)
    let((cell rules words names figure figures)
        cell = CwbTry('CwbCell list(master~>libName master~>cellName))
        rules = CwbRules(cell sim)
        words = CwbTry('CwbLabelSet list(cell))
        names = mapcar('car words)
        foreach(shape master~>shapes
            unless(shape~>pin || shape~>layerName == "instance"
                figure = CwbTry('CwbFigure list(shape))
                when(figure
                    figures = cons(cons("shape" figure) figures)
                    when(caddr(figure) == "label" && nth(3 figure)
                            && index(nth(3 figure) "[@")
                        names = append(CwbAsked(nth(3 figure)) names)))))
        cons(names
            cons(list("symbol" master~>libName master~>cellName master~>viewName
                    CwbCorners(master~>bBox) CwbCorners(CwbBody(master))
                    words list(rules~>propMapping rules~>termOrder))
                append(
                    foreach(mapcar pin CwbPins(master nil nil)
                        append(list("pin" car(pin)) cddr(pin)))
                    reverse(figures)))))
)

; A pin of the schematic. NUMBERS has the number of each symbol.
procedure(CwbEntry(term numbers)
    let((port figures)
        port = CwbPort(term)
        foreach(pin term~>pins
            foreach(fig pin~>figs
                when(fig~>master && numbers[fig~>master]
                    figures = cons(list(numbers[fig~>master] CwbAt(fig~>xy)
                        fig~>orient) figures))))
        append(list("port" car(port) cadr(port) caddr(port) cdddr(port))
            figures))
)

; A device where it stands. ASKED are the parameters whose values are told.
procedure(CwbPlaced(inst number asked)
    let((nets action values name)
        nets = makeTable("CwbNets" nil)
        foreach(term inst~>instTerms nets[term~>name] = term~>net~>name)
        foreach(one inst~>prop
            name = one~>name
            when(name == "nlAction" action = one~>value)
            when(one~>value && member(name asked)
                values = cons(list(name if(stringp(one~>value) one~>value
                    sprintf(nil "%L" one~>value))) values)))
        if(number
            list("device" inst~>name number CwbAt(inst~>xy) inst~>orient
                or(inst~>numInst 1) action
                foreach(mapcar term inst~>master~>terminals nets[term~>name])
                values)
            list("lost" inst~>name inst~>libName inst~>cellName inst~>viewName
                CwbAt(inst~>xy) inst~>orient or(inst~>numInst 1) action
                when(inst~>bBox CwbCorners(inst~>bBox))
                foreach(mapcar term inst~>instTerms
                    list(term~>name term~>net~>name)))))
)

procedure(CwbIsWire(shape)
    shape~>layerName == "wire" && member(shape~>objType '("line" "path"))
)
; What a schematic has beside its wires. NUMBERS has the number of each wire.
procedure(CwbBeside(shape numbers)
    let((figure)
        cond(
            (shape~>layerName == "wire" && shape~>objType == "label"
                list("label" shape~>theLabel CwbAt(shape~>xy) shape~>justify
                    shape~>orient shape~>height
                    when(shape~>parent numbers[shape~>parent])))
            (shape~>layerName == "wire" && shape~>objType != "textDisplay"
                list("dot" CwbCorners(shape~>bBox)))
            (t
                figure = CwbFigure(shape)
                when(figure cons("note" figure)))))
)

; All records of a schematic.
procedure(CwbRecords(cv sim)
    let((numbers asked records master look one (symbols 0) (wires 0))
        numbers = makeTable("CwbNumbers" nil)
        asked = makeTable("CwbAsked" nil)
        foreach(inst cv~>instances
            master = inst~>master
            when(master && !numbers[master]
                numbers[master] = symbols
                symbols = symbols + 1
                look = CwbLook(master sim)
                asked[master] = car(look)
                foreach(record cdr(look) records = cons(record records))))
        foreach(term cv~>terminals
            records = cons(CwbEntry(term numbers) records))
        foreach(inst CwbParts(cv)
            master = inst~>master
            records = cons(CwbPlaced(inst when(master numbers[master])
                when(master asked[master])) records))
        foreach(shape cv~>shapes
            when(CwbIsWire(shape)
                numbers[shape] = wires
                wires = wires + 1
                records = cons(list("wire" mapcar('CwbAt shape~>points)
                    shape~>net~>name if(shape~>objType == "path" t nil))
                    records)))
        foreach(shape cv~>shapes
            unless(CwbIsWire(shape)
                one = CwbTry('CwbBeside list(shape numbers))
                when(one records = cons(one records))))
        reverse(records))
)

; The files that a copy is made from: (lib cell view, when it was saved) of the
; schematic and of each symbol. No time stands at one that is changed and not
; saved, as that copy does not last.
procedure(CwbFiles(cv)
    let((seen key is files)
        seen = makeTable("CwbSeen" nil)
        foreach(one cons(cv cv~>instances)
            key = strcat(one~>libName "/" one~>cellName "/" one~>viewName)
            unless(seen[key]
                seen[key] = t
                is = if(one == cv cv one~>master)
                files = cons(list(one~>libName one~>cellName one~>viewName
                    unless(is~>modifiedButNotSaved CwbSaved(one~>libName
                        one~>cellName one~>viewName))) files)))
        reverse(files))
)
; Are these files still the same?
procedure(CwbIsSame(files)
    files && !setof(one files
        nth(3 one) != CwbSaved(car(one) cadr(one) caddr(one))
            || CwbHeld(car(one) cadr(one) caddr(one))~>modifiedButNotSaved)
)

; The copies that are too long for one answer, until somebody has come for the
; rest: the last two, as (number records). They stay when a newer version of the
; definitions is loaded.
unless(boundp('CwbCopied)
    CwbCopied = nil
    CwbCopies = 0)

; The records of a copy from number FROM on, about SIZE letters of them, and
; where the next ones begin.
procedure(CwbSlice(records from size)
    let((rest some (have 0))
        rest = nthcdr(from records)
        while(rest && have < size
            some = cons(car(rest) some)
            have = have + strlen(sprintf(nil "%L" car(rest)))
            from = from + 1
            rest = cdr(rest))
        list(
            list("records" reverse(some))
            list("next" when(rest from))))
)

; A copy of a schematic. No window is opened. KNOWN are the files of the copy
; that somebody has already: if they are the same, nothing is read, and the
; state is "same".
;   sim     as in CwbRead
;   size    of an answer: CwbMore has the rest
procedure(CwbCopy(lib cell view known sim size)
    let((kind held is cv records some)
        kind = CwbKind(lib cell view)
        held = CwbHeld(lib cell view)
        is = kind == "schematic" && CwbIsSame(known)
        cv = when(kind == "schematic" && !is
            or(held dbOpenCellViewByType(lib cell view nil "r")))
        cond(
            (kind != "schematic" CwbAbsent(kind lib cell view))
            (is list(list("state" "same")))
            (!cv list(list("state" "failed")))
            (t
                unwindProtect(
                    progn(
                        CwbTrouble = nil
                        CwbUnit = float(or(cv~>DBUPerUU 160))
                        records = CwbRecords(cv sim)
                        some = CwbSlice(records 0 size)
                        when(cadr(assoc("next" some))
                            CwbCopies = CwbCopies + 1
                            CwbCopied = cons(list(CwbCopies records)
                                when(CwbCopied list(car(CwbCopied)))))
                        append(
                            list(
                                list("state" "copied")
                                list("unit" CwbUnit)
                                list("edited" if(cv~>modifiedButNotSaved t nil))
                                list("current" CwbIsChecked(cv))
                                list("saved" CwbSaved(lib cell view))
                                list("files" CwbFiles(cv))
                                list("trouble" CwbTrouble)
                                list("number" CwbCopies)
                                list("count" length(records)))
                            some))
                    unless(held dbClose(cv))))))
)
; More of a copy. nil: it is not there any more.
procedure(CwbMore(number from size)
    let((copy)
        copy = assoc(number CwbCopied)
        when(copy CwbSlice(cadr(copy) from size)))
)

; ---------------------------------------------------------------- a change

; Set parameters of a device as its form does: ((name value) ...). The PDK looks
; for them in the form of the cell, so that has the values of the device
; meanwhile, and its own ones again after that.
procedure(CwbSet(inst pairs)
    let((own cell before cdfgData cdfgForm param)
        own = cdfGetInstCDF(inst)
        cell = CwbCell(inst~>libName inst~>cellName)
        unless(own && cell error("%s has no form" inst~>name))
        before = foreach(mapcar one cell~>parameters list(one one~>value))
        unwindProtect(
            progn(
                foreach(one cell~>parameters
                    param = get(own one~>name)
                    when(param one~>value = param~>value))
                cdfgData = cell
                cdfgForm = cell
                foreach(pair pairs
                    param = get(cell car(pair))
                    unless(param error("%s has no parameter %s"
                        inst~>name car(pair)))
                    param~>value = cadr(pair))
                foreach(pair pairs
                    param = get(cell car(pair))
                    when(stringp(param~>callback) && param~>callback != ""
                        CwbTry('evalstring list(param~>callback))))
                cdfUpdateInstParam(inst))
            foreach(pair before
                param = car(pair)
                param~>value = cadr(pair)))
        t)
)

; A change is a list of steps:
;   ("value" device ((parameter old new) ...))   ("fill" device ((parameter new) ...))
;   ("symbol" device lib cell view)              ("name" device new)
;   ("make" device lib cell view place orientation)              ("drop" device)
;   ("wire" points)   ("cut" points)             ("undot" box)
;   ("label" text place justification orientation height points)
;   ("unlabel" text place)

; The name of a device, of a wire by its points, of a label by its text and
; place, of a dot by its box.
procedure(CwbNamed(kind what)
    sprintf(nil "%s %L" kind what)
)
; The name of what a step is about.
procedure(CwbAbout(step)
    let((kind)
        kind = car(step)
        cond(
            (kind == "wire" || kind == "cut" CwbNamed("wire" cadr(step)))
            (kind == "label" || kind == "unlabel"
                CwbNamed("label" list(cadr(step) caddr(step))))
            (kind == "undot" CwbNamed("dot" cadr(step)))
            (t CwbNamed("device" cadr(step)))))
)
; All that a schematic has, by these names.
procedure(CwbKnown(cv)
    let((known key)
        known = makeTable("CwbKnown" nil)
        foreach(inst cv~>instances
            known[CwbNamed("device" inst~>name)] = list(inst))
        foreach(shape cv~>shapes
            when(shape~>layerName == "wire"
                key = cond(
                    (member(shape~>objType '("line" "path"))
                        CwbNamed("wire" mapcar('CwbAt shape~>points)))
                    (shape~>objType == "label"
                        CwbNamed("label" list(shape~>theLabel CwbAt(shape~>xy))))
                    (t CwbNamed("dot" CwbCorners(shape~>bBox))))
                known[key] = cons(shape known[key])))
        known)
)

; Has a parameter this value? Numbers are compared as they are printed.
procedure(CwbHolds(param value)
    param && sprintf(nil "%L" param~>value) == sprintf(nil "%L" value)
)
; Does a step still fit? What it changes has to be there with its old values,
; and what it makes must not. FREE are names of devices that the steps before it
; drop, or give another name.
procedure(CwbFits(known step free)
    let((kind all form)
        kind = car(step)
        all = known[CwbAbout(step)]
        cond(
            (kind == "value"
                form = when(all cdfGetInstCDF(car(all)))
                form && !setof(three caddr(step)
                    !CwbHolds(get(form car(three)) cadr(three))))
            (kind == "name"
                all && (member(caddr(step) free)
                    || !known[CwbNamed("device" caddr(step))]))
            (kind == "make" !all || member(cadr(step) free))
            (member(kind '("fill" "wire" "label")) t)
            (t all)))
)

; The steps that do not fit.
procedure(CwbMisfits(known steps)
    let((free wrong)
        foreach(step steps
            unless(CwbFits(known step free) wrong = cons(step wrong))
            when(member(car(step) '("drop" "name"))
                free = cons(cadr(step) free)))
        reverse(wrong))
)

; Do one step.
procedure(CwbStep(cv known step)
    let((kind name inst master made)
        kind = car(step)
        name = CwbAbout(step)
        inst = car(known[name])
        cond(
            (kind == "value"
                CwbSet(inst foreach(mapcar three caddr(step)
                    list(car(three) caddr(three)))))
            (kind == "fill" CwbSet(inst caddr(step)))
            (kind == "name"
                inst~>name = caddr(step)
                known[CwbNamed("device" caddr(step))] = list(inst))
            (kind == "symbol" || kind == "make"
                master = dbOpenCellViewByType(nth(2 step) nth(3 step) nth(4 step)
                    nil "r")
                unless(master error("no symbol %s in %s" nth(3 step) nth(2 step)))
                if(kind == "make" then
                    made = dbCreateInst(cv master cadr(step)
                        CwbPlace(nth(5 step)) nth(6 step))
                    unless(made error("%s was not placed" cadr(step)))
                    known[name] = list(made)
                else
                    inst~>master = master)
                dbClose(master))
            (kind == "wire"
                made = schCreateWire(cv "draw" "full"
                    mapcar('CwbPlace cadr(step)) 0 0 0 nil nil)
                unless(made error("a wire was not drawn"))
                known[name] = if(listp(made) made list(made)))
            (kind == "label"
                made = schCreateWireLabel(cv
                    car(known[CwbNamed("wire" nth(6 step))])
                    CwbPlace(nth(2 step)) cadr(step) nth(3 step) nth(4 step)
                    "stick" nth(5 step) nil)
                unless(made error("the label %s was not written" cadr(step))))
            (t foreach(one known[name] dbDeleteObject(one)))))
)

; Draw the windows of a cell view anew: a change of the database is not seen
; before that.
procedure(CwbRedraw(cv)
    foreach(win hiGetWindowList()
        when(win~>cellView == cv errset(hiRedraw(win))))
)

; Back to what is saved, in the mode that it had before.
procedure(CwbRestore(lib cell view mode)
    let((cv)
        cv = CwbHeld(lib cell view)
        when(cv && cv~>modifiedButNotSaved
            dbRefreshCellView(cv)
            cv = CwbHeld(lib cell view))
        when(cv
            when(mode == "r" errset(dbReopen(cv "r")))
            CwbRedraw(cv))
        CwbForget(lib cell view))
)

; Change a schematic, check it, and show the devices SHOWN in it. It is not
; saved. If a step does not fit, nothing is changed; if one goes wrong, all is
; as it was saved.
procedure(CwbChange(lib cell view steps shown)
    let((held mode ours edited cv known wrong win new done checked)
        held = CwbHeld(lib cell view)
        ours = when(held && held~>modifiedButNotSaved CwbIsOurs(lib cell view))
        mode = if(ours nth(3 ours) if(held held~>mode "r"))
        edited = held && held~>modifiedButNotSaved && !ours
        ; (this asks nothing, unlike geOpen: it is nil when nobody may change
        ; the schematic, or somebody else does it now)
        cv = unless(edited dbOpenCellViewByType(lib cell view nil "a"))
        cond(
            (edited list(list("state" "edited")))
            (!cv
                list(list("state" "locked")
                    list("lock" CwbLock(ddGetObj(lib cell view "*")~>readPath))))
            (t
                CwbTrouble = nil
                CwbUnit = float(or(cv~>DBUPerUU 160))
                known = CwbKnown(cv)
                wrong = CwbMisfits(known steps)
                unless(wrong
                    win = CwbFront(lib cell view)
                    new = cadr(win)
                    win = car(win))
                cond(
                    (wrong || !win
                        unless(ours when(mode == "r" errset(dbReopen(cv "r"))))
                        dbClose(cv)
                        list(
                            list("state" if(wrong "moved" "failed"))
                            list("wrong" wrong)))
                    (t
                        done = errset(progn(
                            foreach(step steps CwbStep(cv known step))
                            checked = schCheck(cv)
                            t))
                        unless(done
                            CwbTrouble = sprintf(nil "%L" errset.errset))
                        if(done then
                            unless(ours
                                CwbForget(lib cell view)
                                CwbOurs = cons(list(lib cell view mode
                                    CwbSaved(lib cell view)) CwbOurs))
                            CwbRedraw(cv)
                            CwbPoint(win cv setof(inst cv~>instances
                                member(inst~>name shown)) new)
                        else
                            CwbRestore(lib cell view mode))
                        dbClose(cv)
                        list(
                            list("state" if(done "changed" "failed"))
                            list("errors" car(checked))
                            list("warnings" cadr(checked))
                            list("trouble" CwbTrouble)))))))
)

; Check and save our change. With an error it is not saved. "closed": it is not
; open there any more, so there is nothing to save.
procedure(CwbKeep(lib cell view)
    let((cv ours is)
        cv = CwbHeld(lib cell view)
        ours = CwbIsOurs(lib cell view)
        if(!ours || !cv || !cv~>modifiedButNotSaved then
            CwbForget(lib cell view)
            list(list("state" "closed"))
        else
            is = CwbCheckAndSave(cv)
            cond(
                (car(is) == "errors"
                    list(list("state" "errors") list("errors" cadr(is))))
                (car(is) == "failed" list(list("state" "failed")))
                (t
                    when(nth(3 ours) == "r" errset(dbReopen(cv "r")))
                    CwbForget(lib cell view)
                    CwbRedraw(cv)
                    list(list("state" "saved")
                        list("saved" CwbSaved(lib cell view)))))))
)

; Take our change back, and with it all that is not saved in the schematic.
; "closed": the designer has saved it there, so nothing is thrown away.
procedure(CwbBack(lib cell view)
    let((ours cv)
        ours = CwbIsOurs(lib cell view)
        if(ours then
            CwbRestore(lib cell view nth(3 ours))
            cv = CwbHeld(lib cell view)
            list(list("state" if(cv && cv~>modifiedButNotSaved "failed" "back")))
        else
            CwbForget(lib cell view)
            list(list("state" "closed"))))
)

; Whether changes of '((lib cell view) ...) are saved: (is it open, has it
; changes that are not saved, are they ours, when was it saved) for each.
procedure(CwbStates(views)
    list(list("states" foreach(mapcar one views
        let((cv)
            cv = CwbHeld(car(one) cadr(one) caddr(one))
            list(if(cv t nil) if(cv && cv~>modifiedButNotSaved t nil)
                if(CwbIsOurs(car(one) cadr(one) caddr(one)) t nil)
                CwbSaved(car(one) cadr(one) caddr(one)))))))
)

CwbVersion = 13
))
