; From a netlist to the schematic it was written from, and back.
; Circuit Workbench sends this to Virtuoso. It opens a schematic for reading,
; selects and zooms. It writes nothing into a library and closes nothing.
; The definitions are made once in a Virtuoso session, not at every jump.

unless(boundp('CwbVersion) && CwbVersion == 3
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
            ((!tail) list(list(word)))
            ((substring(tail 1 1) == substring(word 1 1))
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
; many figures the selection filter of Virtuoso kept out.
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
            box = CwbBox(figs)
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

; ---------------------------------------------------------------- the jump

; Show a cell view, select the instances and nets named as in the netlist.
;   lib     "" when the netlist does not say it: the answer has the libraries
;           with such a cell view
;   insts   '(("xm0" "nch_mac") ...)   first word of the line, cell or model
;   nets    '("out_0" ...)
; The answer is a list of (word value).
procedure(CwbJump(lib cell view insts nets)
    let((kind win new held cv figs found several missing kept)
        kind = CwbKind(lib cell view)
        win = when(kind CwbWindow(lib cell view))
        cond(
            ; geOpen would raise a dialog here, and that holds all of Virtuoso
            ((kind != "schematic")
                list(
                    list("state" "absent")
                    list("what" cond(
                        (kind kind)
                        ((lib == "" || !ddGetObj(lib)) "library")
                        ((!ddGetObj(lib cell)) "cell")
                        (t "view")))
                    list("libs" CwbElsewhere(cell view))
                    list("views" let(((dd lib != "" && ddGetObj(lib cell)))
                        when(dd dd~>views~>name)))))
            (t
                CwbTrouble = nil
                if(win then
                    errset(when(hiGetWindowIconifyState(win) hiDeiconifyWindow(win)))
                    CwbTry('hiRaiseWindow list(win))
                else
                    ; another mode than in memory would raise a dialog too
                    held = CwbHeld(lib cell view)
                    win = geOpen(?lib lib ?cell cell ?view view
                        ?viewType "schematic"
                        ?mode if(held && held~>mode != "r" "a" "r"))
                    win = or(CwbWindow(lib cell view) win)
                    new = t)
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
                CwbNow = list(win cv figs)
                when(figs
                    kept = CwbTry('CwbShow nil)
                    when(new unless(errset(hiEnqueueCmd("CwbShow()"))
                        errset(hiRegTimer("CwbShow()" 2)))))
                if(cv then
                    list(
                        list("state" "shown")
                        list("new" new)
                        list("mode" cv~>mode)
                        list("found" reverse(found))
                        list("several" several)
                        list("missing" reverse(missing))
                        list("kept" when(kept && kept > 0 kept))
                        list("trouble" CwbTrouble)
                        list("edited" if(cv~>modifiedButNotSaved t nil))
                        list("saved" CwbSaved(lib cell view)))
                else
                    list(list("state" "failed"))))
        ))
)

; ---------------------------------------------------------------- the way back

; Which schematic is in front in Virtuoso and what is selected in it, in the
; words of the netlist.
procedure(CwbHere()
    let((win cv others insts nets)
        win = hiGetCurrentWindow()
        cv = when(win win~>cellView)
        unless(cv                          ; the CIW is in front, for example
            others = setof(one hiGetWindowList()
                one~>cellView && CwbSelected(one))
            when(length(others) == 1
                win = car(others)
                cv = win~>cellView))
        when(cv
            foreach(fig CwbSelected(win)
                cond(
                    ((stringp(fig~>cellName) && stringp(fig~>name))
                        unless(fig~>purpose == "pin"
                            insts = append(CwbMembers(fig~>name) insts)))
                    ((fig~>net)
                        nets = append(CwbMembers(fig~>net~>name) nets))))
            list(
                list("lib" cv~>libName)
                list("cell" cv~>cellName)
                list("view" cv~>viewName)
                list("insts" mapcar('CwbPlain insts))
                list("nets" mapcar('CwbPlain nets)))))
)

CwbVersion = 3
))
