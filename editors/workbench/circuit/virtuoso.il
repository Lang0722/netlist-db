; From a netlist to the schematic it was written from, and back.
; Circuit Workbench sends this to Virtuoso. It opens a schematic for reading,
; selects and zooms (CwbJump), and the menu of a right click in a schematic
; gets an entry for the way back (CwbMenu). It changes a schematic only in
; CwbChange, which leaves it unsaved, and saves one only in CwbKeep. The user
; asks for each of them.
; The definitions are made once in a Virtuoso session, not at every jump.

unless(boundp('CwbVersion) && CwbVersion == 6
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

; What a figure is in words of the netlist: ("insts" names) or ("nets" names).
procedure(CwbMeans(fig)
    cond(
        (fig~>purpose == "pin"          ; a pin of the schematic is a net
            list("nets" CwbMembers(fig~>pin~>net~>name)))
        (stringp(fig~>cellName) && stringp(fig~>name)
            list("insts" CwbMembers(fig~>name)))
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
                if(car(one) == "insts" then
                    insts = append(cadr(one) insts)
                else
                    nets = append(cadr(one) nets)))
            list(
                list("lib" cv~>libName)
                list("cell" cv~>cellName)
                list("view" cv~>viewName)
                list("way" car(errset(CwbWay(win cv))))
                list("insts" mapcar('CwbPlain insts))
                list("nets" mapcar('CwbPlain nets)))))
)

; ---------------------------------------------------------------- the entry in a menu

; These stay when a newer version of the definitions is loaded.
;   CwbPosts    the programs that want to be told: the file that each of them
;               reads, or "" for one on another machine, which comes to ask
;   CwbWish     what the user has asked for last, and nobody has shown yet
;   CwbSent     the files that have it
;   CwbCount    how often something was asked for
;   CwbFilled   menus with our entry that do not tell what is in them
;   CwbHooked   does Virtuoso report new windows?
;   CwbTold     what the user knows of the entry: "there" or "failed"
unless(boundp('CwbPosts)
    CwbPosts = CwbWish = CwbSent = CwbFilled = CwbHooked = CwbTold = nil
    CwbCount = 0)

; For the user: in the main window of Virtuoso, and in a box that holds
; nothing up.
procedure(CwbTell(text)
    printf("Circuit Workbench: %s\n" text)
    errset(hiDisplayAppDBox(?name 'CwbNote ?dboxBanner "Circuit Workbench"
        ?dboxText text ?dialogStyle 'modeless ?buttonLayout 'Close))
)

procedure(CwbHas(menu)
    member(menu CwbFilled) || setof(item hiGetMenuItems(menu)
        item == 'CwbItem || car(errset(item->_name)) == 'CwbItem)
)

; Our entry, at the end of a menu.
procedure(CwbFill(menu)
    hiInsertMenuItem(menu
        hiCreateMenuItem(?name 'CwbItem ?itemText "Show in Circuit Workbench"
            ?callback "CwbSend()")
        length(hiGetMenuItems(menu)))
    unless(CwbHas(menu) CwbFilled = cons(menu CwbFilled))
)

; The entry in all menus of a right click in a schematic, whether it is open
; for reading or can be changed: "there", "failed", or "later", when the menus
; are not made yet. Virtuoso makes them for the first schematic.
procedure(CwbOffer()
    let((menu state (count 0))
        foreach(get '(schGetPopUpMenu schGetViewPopUpMenu)
            when(isCallable(get)
                foreach(kind '("instance" "instPin" "schPin" "wire" "label"
                        "schMultiple" "schNone" "schStandard")
                    menu = car(errset(apply(get list(kind))))
                    when(menu && hiIsMenu(menu)
                        unless(CwbHas(menu) CwbTry('CwbFill list(menu)))
                        when(CwbHas(menu) count = count + 1)))))
        state = cond(
            (count > 0 "there")
            (setof(win hiGetWindowList()
                win~>cellView~>cellViewType == "schematic") "failed")
            (t "later"))
        unless(state == "later" || state == CwbTold
            CwbTold = state
            printf("Circuit Workbench: a right click in a schematic %s\n"
                if(state == "there" "has the entry \"Show in Circuit Workbench\"."
                    strcat("could not get its entry. " or(CwbTrouble "")))))
        state)
)

; Virtuoso calls this for each new window with a schematic.
procedure(CwbOpened(args)
    CwbTrouble = nil
    CwbTry('CwbOffer nil)
    t
)

; The entry, for the program that reads the file POST ("": see above).
procedure(CwbMenu(post)
    let((state)
        unless(member(post CwbPosts) CwbPosts = cons(post CwbPosts))
        CwbTrouble = nil
        unless(CwbHooked
            CwbTry('deRegUserTriggers list("schematic" nil nil 'CwbOpened))
            CwbHooked = !CwbTrouble)
        state = CwbTry('CwbOffer nil)
        list(
            list("state" or(state "failed"))
            list("trouble" CwbTrouble)))
)

; A value in a file, written as the bridge writes one.
procedure(CwbWrite(file value)
    let((port)
        port = outfile(file "w")
        when(port
            fprintf(port "%L\n" value)
            close(port)
            t))
)

; What the entry does: the programs are told what is selected.
procedure(CwbSend()
    CwbTrouble = nil
    CwbCount = CwbCount + 1
    CwbWish = CwbTry('CwbHere nil)
    CwbSent = when(CwbWish setof(file CwbPosts
        file != "" && CwbTry('CwbWrite list(file CwbWish))))
    cond(
        (!CwbWish
            CwbTell(strcat("There is no schematic in this window. "
                or(CwbTrouble ""))))
        (CwbSent
            hiRegTimer(sprintf(nil "CwbOver(%d)" CwbCount) 50))
        (member("" CwbPosts)            ; it asks when its window is in front
            printf("Circuit Workbench: click into its window now.\n")
            hiRegTimer(sprintf(nil "CwbOver(%d)" CwbCount) 3000))
        (t
            CwbTell(strcat("What is selected could not be written into a file. "
                or(CwbTrouble "")))))
)

; After a while it is not wanted any more: after five seconds, or after five
; minutes by a program that comes to ask. Who reads a file takes it away: one
; that is still there was read by nobody.
procedure(CwbOver(count)
    let((left)
        when(count == CwbCount
            left = setof(file CwbSent isFile(file))
            foreach(file left errset(deleteFile(file)))
            when(left && length(left) == length(CwbSent)
                CwbTell(strcat("No answer. Open the netlist that has this "
                    "schematic there, and try again.")))
            CwbWish = CwbSent = nil))
)

; For a program on another machine: what was asked for since it was here.
procedure(CwbTake()
    let((wish)
        wish = CwbWish
        CwbWish = nil
        wish)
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
    let((kind held cv file found parts forms is)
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
                        is = errset(dbIsConnCurrent(cv))
                        append(
                            list(
                                list("state" "read")
                                list("unit" CwbUnit)
                                list("mode" when(held held~>mode))
                                list("edited" if(cv~>modifiedButNotSaved t nil))
                                list("ours" if(CwbIsOurs(lib cell view) t nil))
                                list("current" if(is if(car(is) t nil) t))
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
    let((cv ours checked)
        cv = CwbHeld(lib cell view)
        ours = CwbIsOurs(lib cell view)
        if(!ours || !cv || !cv~>modifiedButNotSaved then
            CwbForget(lib cell view)
            list(list("state" "closed"))
        else
            checked = schCheck(cv)
            cond(
                (car(checked) && car(checked) > 0
                    list(list("state" "errors") list("errors" car(checked))))
                (!dbSave(cv) list(list("state" "failed")))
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

CwbVersion = 6
))
