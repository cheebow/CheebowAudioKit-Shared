// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cheebow/audio/ui/Modulation.h"

#include "cheebow/audio/ui/Focus.h"
#include "cheebow/audio/ui/Theme.h"

#include <algorithm>

namespace cheebow::audio::ui
{
// ============================================================================ ring geometry and drawing
ModRingGeometry ModRingGeometry::around (const juce::Slider& slider, juce::Point<int> sliderOrigin, float outset, float inset)
{
    auto& s = const_cast<juce::Slider&> (slider); // (JUCE: getSliderLayout and getRotaryParameters are not all const)
    const auto layout = s.getLookAndFeel().getSliderLayout (s);
    const auto rotary = s.getRotaryParameters();
    return fromRotary (layout.sliderBounds.translated (sliderOrigin.x, sliderOrigin.y).toFloat(), rotary.startAngleRadians,
                       rotary.endAngleRadians, outset, inset);
}

ModRingGeometry ModRingGeometry::fromRotary (juce::Rectangle<float> area, float startAngle, float endAngle, float outset, float inset)
{
    const auto bounds = area.reduced (inset);
    ModRingGeometry g;
    g.centre = bounds.getCentre();
    g.radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f + outset;
    g.start = startAngle;
    g.end = endAngle;
    return g;
}

void drawModRange (juce::Graphics& g, const ModRingGeometry& ring, float fromProportion, float toProportion, juce::Colour colour, float thickness)
{
    const float from = ring.angleAt (fromProportion), to = ring.angleAt (toProportion);
    juce::Path arc;
    arc.addCentredArc (ring.centre.x, ring.centre.y, ring.radius, ring.radius, 0.0f, from, juce::jmax (to, from + 0.02f), true);
    g.setColour (colour);
    g.strokePath (arc, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void drawModHandle (juce::Graphics& g, juce::Point<float> centre, bool active, juce::Colour ring, juce::Colour activeFill, juce::Colour background)
{
    const auto box = juce::Rectangle<float> (modRing::handleDiameter, modRing::handleDiameter).withCentre (centre);
    g.setColour (background);
    g.fillEllipse (box);
    g.setColour (active ? activeFill : ring);
    if (active) g.fillEllipse (box.reduced (1.5f));
    g.drawEllipse (box, modRing::handleStroke);
}

void drawLiveDot (juce::Graphics& g, juce::Point<float> centre, juce::Colour dot, juce::Colour background)
{
    const auto box = juce::Rectangle<float> (modRing::liveDotDiameter, modRing::liveDotDiameter).withCentre (centre);
    g.setColour (background);
    g.fillEllipse (box.expanded (1.0f));
    g.setColour (dot);
    g.fillEllipse (box);
}

void drawDropRing (juce::Graphics& g, const ModRingGeometry& ring, juce::Colour colour, float thickness)
{
    juce::Path whole;
    whole.addCentredArc (ring.centre.x, ring.centre.y, ring.radius, ring.radius, 0.0f, ring.start, ring.end, true);
    g.setColour (colour);
    g.strokePath (whole, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// ============================================================================ live dot
void LiveValueClock::observe (juce::uint32 audioBlocks, juce::uint32 nowMs) noexcept
{
    now = nowMs == 0 ? 1 : nowMs; // (0 means "never")
    if (! seenOnce || audioBlocks != seen)
    {
        if (seenOnce) changedAt = now;
        seenOnce = true;
        seen = audioBlocks;
    }
}

bool LiveDotHold::update (bool running, bool moving, juce::uint32 nowMs) noexcept
{
    if (nowMs == 0) nowMs = 1; // (0 means "never")
    if (running && moving) movedAt = nowMs;
    return running && movedAt != 0 && nowMs - movedAt < modRing::liveHoldMs;
}

// ============================================================================ ModHandleLayer
ModHandleLayer::ModHandleLayer()
{
    setInterceptsMouseClicks (true, false);
    setAlwaysOnTop (true);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    setVisible (false);
}

bool ModHandleLayer::usable() const
{
    return (callbacks.enabled == nullptr || callbacks.enabled()) && callbacks.geometry != nullptr && callbacks.storedProportion != nullptr;
}

bool ModHandleLayer::shown() const { return ! handles.empty() && usable(); }

bool ModHandleLayer::badgeShown() const { return count >= 2 && usable(); }

void ModHandleLayer::setRouteCount (int next)
{
    next = juce::jmax (0, next);
    if (next == count) return;
    count = next;
    if (count < 2) badgeHover = badgePressed = false;
    setVisible (dragRoute >= 0 || ! handles.empty() || count >= 2);
    repaintOwner();
}

juce::Point<float> ModHandleLayer::badgeCentre() const
{
    if (! badgeShown()) return {};
    const auto ring = callbacks.geometry();
    // リングの右上のすぐ外 (1 時半)。真下の切れ目は、値の表示に重なる (小さいノブでは数字が読めなくなる)。
    // 部品の外へ出ないように収める。
    const float half = modRing::badgeDiameter * 0.5f;
    auto c = ring.centre.getPointOnCircumference (ring.radius + half - 1.0f, juce::MathConstants<float>::pi * 0.25f);
    const auto area = getLocalBounds().toFloat().reduced (half + 0.5f);
    if (! area.isEmpty()) c = area.getConstrainedPoint (c);
    return c;
}

bool ModHandleLayer::badgeAt (juce::Point<float> pos) const
{
    return badgeShown() && badgeCentre().getDistanceFrom (pos) <= modRing::badgeDiameter * 0.5f + 2.0f;
}

juce::MouseCursor ModHandleLayer::getMouseCursor()
{
    return badgeHover && dragRoute < 0 ? juce::MouseCursor (juce::MouseCursor::PointingHandCursor) : juce::MouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

void ModHandleLayer::repaintOwner()
{
    if (auto* owner = getParentComponent()) owner->repaint();
    else repaint();
}

void ModHandleLayer::setHandles (std::vector<ModHandle> next)
{
    if (next == handles) return;
    handles = std::move (next);
    const auto has = [this] (int route) { return std::any_of (handles.begin(), handles.end(), [route] (const ModHandle& h) { return h.route == route; }); };
    if (! has (preferred)) preferred = -1;
    if (hoverRoute >= 0 && ! has (hoverRoute)) hoverRoute = -1;
    setVisible (dragRoute >= 0 || ! handles.empty() || count >= 2);
    repaintOwner();
}

juce::Point<float> ModHandleLayer::toOwner (juce::Point<float> p) const
{
    auto* owner = getParentComponent();
    return owner != nullptr ? owner->getLocalPoint (this, p) : p;
}

juce::Point<float> ModHandleLayer::handlePoint (int route) const
{
    if (! shown()) return {};
    for (const auto& h : handles)
        if (h.route == route) return callbacks.geometry().pointAt (callbacks.storedProportion() + h.position());
    return {};
}

std::vector<int> ModHandleLayer::drawOrder() const
{
    std::vector<int> order;
    for (const auto& h : handles) order.push_back (h.route);
    // the chosen one, then the one being used, on top
    for (const int top : { preferred, activeHandle() })
        if (auto it = std::find (order.begin(), order.end(), top); it != order.end())
        {
            order.erase (it);
            order.push_back (top);
        }
    return order;
}

std::vector<int> ModHandleLayer::handlesAt (juce::Point<float> pos) const
{
    std::vector<int> out;
    if (! shown()) return out;
    const auto ring = callbacks.geometry();
    const float base = callbacks.storedProportion();
    for (const int route : drawOrder())
        for (const auto& h : handles)
            if (h.route == route && ring.pointAt (base + h.position()).getDistanceFrom (pos) <= modRing::handleHitRadius) out.push_back (route);
    return out;
}

int ModHandleLayer::handleAt (juce::Point<float> pos) const
{
    const auto here = handlesAt (pos);
    return here.empty() ? -1 : here.back(); // the one drawn last (the chosen one when it is here)
}

void ModHandleLayer::pickNextAt (juce::Point<float> pos)
{
    auto here = handlesAt (pos);
    if (here.size() < 2) return;
    // in list order (stable while cycling), the one after the current top
    std::sort (here.begin(), here.end());
    const int top = handleAt (pos);
    const auto it = std::find (here.begin(), here.end(), top);
    preferred = (it == here.end() || std::next (it) == here.end()) ? here.front() : *std::next (it);
    hoverRoute = preferred;
    repaintOwner();
}

void ModHandleLayer::beginDrag (int route)
{
    if (route < 0 || ! shown()) return;
    for (const auto& h : handles)
        if (h.route == route)
        {
            dragRoute = route;
            dragAmount = h.amount;
            lastDy = 0.0f;
            moved = false;
            if (callbacks.beginDrag) callbacks.beginDrag (route);
            repaintOwner();
            return;
        }
}

void ModHandleLayer::dragTo (float dy, bool fine)
{
    if (dragRoute < 0) return;
    if (juce::exactlyEqual (dy, lastDy)) return;
    dragAmount = juce::jlimit (-1.0f, 1.0f, dragAmount - (dy - lastDy) / modRing::pixelsPerUnit * (fine ? modRing::fineFactor : 1.0f));
    lastDy = dy;
    moved = true;
    if (callbacks.setAmount) callbacks.setAmount (dragRoute, std::round (dragAmount / modRing::amountStep) * modRing::amountStep);
}

void ModHandleLayer::endDrag()
{
    if (dragRoute < 0) return;
    const int route = dragRoute;
    dragRoute = -1;
    if (callbacks.endDrag) callbacks.endDrag (route, std::round (dragAmount / modRing::amountStep) * modRing::amountStep);
    setVisible (! handles.empty() || count >= 2);
    repaintOwner();
}

void ModHandleLayer::paintHandles (juce::Graphics& g, juce::Colour ring, juce::Colour activeFill, juce::Colour background) const
{
    if (shown())
    {
        const auto geometry = callbacks.geometry();
        const float base = callbacks.storedProportion();
        for (const int route : drawOrder())
            for (const auto& h : handles)
                if (h.route == route) drawModHandle (g, geometry.pointAt (base + h.position()), route == activeHandle(), ring, activeFill, background);
    }
    if (badgeShown())
    {
        // 件数の印: 背景色の縁、ring の色の丸、背景色の数字。乗ると明るく
        const auto c = badgeCentre();
        const float d = modRing::badgeDiameter;
        g.setColour (background);
        g.fillEllipse (juce::Rectangle<float> (d + 2.0f, d + 2.0f).withCentre (c));
        g.setColour (badgeHover || badgePressed ? activeFill : ring);
        g.fillEllipse (juce::Rectangle<float> (d, d).withCentre (c));
        g.setColour (background);
        g.setFont (juce::FontOptions (count > 9 ? 8.5f : 10.0f, juce::Font::bold));
        g.drawText (count > 99 ? juce::String ("99+") : juce::String (count), juce::Rectangle<float> (d + 6.0f, d).withCentre (c), juce::Justification::centred, false);
    }
}

bool ModHandleLayer::hitTest (int x, int y)
{
    const auto pos = toOwner ({ (float) x, (float) y });
    return handleAt (pos) >= 0 || badgeAt (pos);
}

juce::String ModHandleLayer::getTooltip()
{
    if (badgeHover && activeHandle() < 0) return juce::String (count) + " routes on this control: click to see and edit them";
    const int route = activeHandle();
    if (route < 0 || callbacks.describe == nullptr) return {};
    auto text = callbacks.describe (route) + "  (drag up / down to change; Shift = fine)";
    const auto here = handlesAt (toOwner (getMouseXYRelative().toFloat()));
    if (here.size() > 1)
    {
        auto sorted = here;
        std::sort (sorted.begin(), sorted.end());
        const auto index = (int) (std::find (sorted.begin(), sorted.end(), route) - sorted.begin()) + 1;
        text << "\n" << index << " / " << (int) sorted.size() << " handles here: click to pick the next";
    }
    return text;
}

void ModHandleLayer::setHover (int route)
{
    if (route == hoverRoute) return;
    hoverRoute = route;
    repaintOwner();
}

void ModHandleLayer::mouseMove (const juce::MouseEvent& e)
{
    const auto pos = toOwner (e.position);
    const int route = handleAt (pos);
    const bool onBadge = route < 0 && badgeAt (pos);
    if (onBadge != badgeHover)
    {
        badgeHover = onBadge;
        repaintOwner();
    }
    setHover (route);
}

void ModHandleLayer::mouseExit (const juce::MouseEvent&)
{
    if (badgeHover)
    {
        badgeHover = false;
        repaintOwner();
    }
    setHover (-1);
}

void ModHandleLayer::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        if (callbacks.showMenu) callbacks.showMenu();
        return;
    }
    pressedAt = toOwner (e.position);
    const int route = handleAt (pressedAt);
    badgePressed = route < 0 && badgeAt (pressedAt);   // つまみが印に重なっていれば、つまみが先
    if (badgePressed) repaintOwner();
    else beginDrag (route);
}

void ModHandleLayer::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    dragTo ((float) e.getDistanceFromDragStartY(), e.mods.isShiftDown());
}

void ModHandleLayer::mouseUp (const juce::MouseEvent& e)
{
    if (badgePressed)
    {
        badgePressed = false;
        repaintOwner();
        if (! e.mods.isPopupMenu() && badgeAt (toOwner (e.position)) && callbacks.showRoutes) callbacks.showRoutes();
        return;
    }
    if (e.mods.isPopupMenu() || dragRoute < 0) return;
    const bool clicked = ! moved;
    endDrag();
    if (clicked) pickNextAt (pressedAt); // a click on stacked handles picks the next one
}

// ============================================================================ source focus
void ModFocus::set (const juce::String& sourceKey)
{
    if (sourceKey == key) return;
    key = sourceKey;
    if (onChange) onChange();
}

void ModFocus::toggle (const juce::String& sourceKey) { set (sourceKey == key ? juce::String() : sourceKey); }

std::vector<ModHandle> visibleHandles (const std::vector<ModKnobRoute>& routes, const ModFocus& focus)
{
    std::vector<ModHandle> out;
    if (focus.active())
    {
        for (const auto& r : routes)
            if (r.source == focus.source()) out.push_back ({ r.route, r.amount, r.scale });
    }
    else if (routes.size() == 1)
    {
        out.push_back ({ routes.front().route, routes.front().amount, routes.front().scale });
    }
    return out;
}

// ============================================================================ per-knob route popup
namespace
{
constexpr int popupWidth = 500;
constexpr int popupWideWidth = 600;   // 行に detail・移動のボタンがあるとき (ソースの側の一覧)
constexpr int popupPad = 12;
constexpr int popupTitle = 26;
constexpr int popupFooter = 30;
} // namespace

struct ModRoutePopup::Row final : juce::Component
{
    Row (ModRoutePopup& o, const ModRouteRow& r) : owner (o), data (r)
    {
        amount.setSliderStyle (juce::Slider::LinearHorizontal);
        amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 66, 20);
        amount.setRange (-100.0, 100.0, 0.1);
        amount.setNumDecimalPlacesToDisplay (1);
        amount.setTextValueSuffix (" %");
        amount.setDoubleClickReturnValue (false, 0.0);
        amount.setWantsKeyboardFocus (false);
        amount.setValue (static_cast<double> (r.amount) * 100.0, juce::dontSendNotification);
        amount.setTooltip ("Amount of this route (-100 % .. +100 %)");
        amount.onDragStart = [this] {
            dragging = true;
            owner.editing = true;
            if (owner.callbacks.beginAmount) owner.callbacks.beginAmount (data.route);
        };
        amount.onValueChange = [this] {
            const float v = static_cast<float> (amount.getValue() / 100.0);
            if (dragging)
            {
                if (owner.callbacks.setAmount) owner.callbacks.setAmount (data.route, v);
                return;
            }
            // 数値の入力など、ドラッグでない変更: 1 回の操作として渡す。その間は行を作り直さない (製品が、この 3 つの
            // 中から refresh() を呼んでも、値を知らせている途中のスライダーを壊さない)。読み直しは、戻ったあと
            juce::Component::SafePointer<ModRoutePopup> popup (&owner);
            const int route = data.route;
            const bool wasEditing = owner.editing;
            owner.editing = true;
            if (popup != nullptr && popup->callbacks.beginAmount) popup->callbacks.beginAmount (route);
            if (popup != nullptr && popup->callbacks.setAmount) popup->callbacks.setAmount (route, v);
            if (popup != nullptr && popup->callbacks.endAmount) popup->callbacks.endAmount (route, v);
            if (popup == nullptr) return;          // 製品が、処理の中で一覧を閉じた
            popup->editing = wasEditing;
            popup->refreshSoon();
        };
        amount.onDragEnd = [this] {
            dragging = false;
            owner.editing = false;
            if (owner.callbacks.endAmount) owner.callbacks.endAmount (data.route, static_cast<float> (amount.getValue() / 100.0));
        };
        addAndMakeVisible (amount);

        polarity.setButtonText (r.polarityText.isNotEmpty() ? r.polarityText : juce::String (r.bipolar ? "Bi" : "Uni"));
        polarity.setTooltip (r.polarityTip.isNotEmpty() ? r.polarityTip : juce::String ("Polarity: Bi = the source swings both ways, Uni = one way"));
        polarity.onClick = [this] {
            if (data.polarityText.isNotEmpty() && owner.callbacks.cyclePolarity) owner.callbacks.cyclePolarity (data.route);
            else if (owner.callbacks.setBipolar) owner.callbacks.setBipolar (data.route, ! data.bipolar);
            owner.refreshSoon();
        };
        addChildComponent (polarity);
        polarity.setVisible (r.hasPolarity);

        on.setButtonText (r.on ? "On" : "Off");
        on.setTooltip ("Turn this route on or off (it stays in the Matrix)");
        on.onClick = [this] { if (owner.callbacks.setOn) owner.callbacks.setOn (data.route, ! data.on); owner.refreshSoon(); };
        addAndMakeVisible (on);

        matrix.setTooltip ("Show this route in the Matrix");
        matrix.onClick = [this] {
            const auto show = owner.callbacks.showInMatrix;
            const int route = data.route;
            owner.requestClose();              // この行は、ここで壊れることがある
            if (show) show (route);
        };
        addChildComponent (matrix);
        matrix.setVisible (owner.callbacks.showInMatrix != nullptr);

        go.setTooltip ("Show this destination (opens its tab and marks the knob)");
        go.onClick = [this] { goToDestination(); };
        addChildComponent (go);
        go.setVisible (r.canGoTo && owner.callbacks.goTo != nullptr);

        remove.setTooltip ("Delete this route");
        remove.onClick = [this] { if (owner.callbacks.remove) owner.callbacks.remove (data.route); owner.refreshSoon(); };
        addAndMakeVisible (remove);
        for (auto* b : { &polarity, &on, &matrix, &go, &remove }) b->setWantsKeyboardFocus (false);
    }

    void goToDestination()
    {
        const auto jump = owner.callbacks.goTo;
        const int route = data.route;
        owner.requestClose();              // この行は、ここで壊れることがある
        if (jump) jump (route);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        // 行き先の名前のクリックでも移動する (ボタンと同じ)
        if (go.isVisible() && nameArea.contains (e.getPosition()) && ! e.mouseWasDraggedSinceMouseDown()) goToDestination();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        setMouseCursor (go.isVisible() && nameArea.contains (e.getPosition()) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (0, 2);
        nameArea = r.removeFromLeft (owner.wide ? 178 : 118);
        r.removeFromLeft (6);
        remove.setBounds (r.removeFromRight (26));
        r.removeFromRight (4);
        if (matrix.isVisible()) { matrix.setBounds (r.removeFromRight (56)); r.removeFromRight (4); }
        if (owner.anyGo)   // 列をそろえる: 移動できない行 (Matrix だけの行き先) は、その場所を空ける
        {
            const auto place = r.removeFromRight (34);
            r.removeFromRight (4);
            if (go.isVisible()) go.setBounds (place);
        }
        on.setBounds (r.removeFromRight (40));
        r.removeFromRight (4);
        if (owner.anyPolarity)
        {
            const auto place = r.removeFromRight (owner.widePolarity ? 46 : 40);
            r.removeFromRight (4);
            if (polarity.isVisible()) polarity.setBounds (place);
        }
        amount.setBounds (r);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& tok = themeOf (*this);
        auto name = nameArea;
        if (! data.colour.isTransparent())
        {
            g.setColour (data.colour.withMultipliedAlpha (data.on ? 1.0f : tok.disabledAlpha));
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ static_cast<float> (name.getX()) + 5.0f, static_cast<float> (name.getCentreY()) }));
            name.removeFromLeft (14);
        }
        g.setColour (data.on ? tok.text : tok.textSecondary);
        g.setFont (tok.font (13.0f, true));
        if (data.detail.isEmpty())
        {
            g.drawText (data.source, name, juce::Justification::centredLeft, true);
            return;
        }
        // 2 行: 名前と、その下の小さい字 (タブ・セクション、Matrix だけの行き先の印)
        g.drawText (data.source, name.removeFromTop (name.getHeight() / 2 + 2), juce::Justification::centredLeft, true);
        g.setColour (tok.textSecondary.withMultipliedAlpha (data.on ? 1.0f : 0.8f));
        g.setFont (tok.font (10.5f, false));
        g.drawText (data.detail, name, juce::Justification::centredLeft, true);
    }

    ModRoutePopup& owner;
    ModRouteRow data;
    juce::Slider amount;
    juce::TextButton polarity, on, matrix { "Matrix" }, go { "Go" }, remove { "x" };
    juce::Rectangle<int> nameArea;
    bool dragging = false;
};

ModRoutePopup::ModRoutePopup (juce::String t, juce::Rectangle<int> anchorInParent, Callbacks c)
    : title (std::move (t)), anchor (anchorInParent), callbacks (std::move (c))
{
    setWantsKeyboardFocus (true);
    allowKeyboardFocus (*this);   // 出ている間は Escape を受ける (フォーカスの見張りが受け皿へ移さない)
    setTitle (title);
    for (auto* b : { &close, &prev, &next })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    close.setTooltip ("Close (Esc)");
    prev.setTooltip ("Previous routes");
    next.setTooltip ("More routes");
    close.onClick = [this] { requestClose(); };
    prev.onClick = [this] { setPage (pageIndex - 1); };
    next.onClick = [this] { setPage (pageIndex + 1); };
    rebuild();
    startTimer (150);
}

ModRoutePopup::~ModRoutePopup() { stopTimer(); }

int ModRoutePopup::numPages() const noexcept { return juce::jmax (1, (static_cast<int> (all.size()) + rowsPerPage - 1) / rowsPerPage); }

void ModRoutePopup::setPage (int index)
{
    index = juce::jlimit (0, numPages() - 1, index);
    if (index == pageIndex) return;
    pageIndex = index;
    rebuild();
}

int ModRoutePopup::routeOfRow (int row) const { return juce::isPositiveAndBelow (row, rows.size()) ? rows[row]->data.route : -1; }
juce::Slider* ModRoutePopup::amountSlider (int row) { return juce::isPositiveAndBelow (row, rows.size()) ? &rows[row]->amount : nullptr; }
juce::Button* ModRoutePopup::polarityButton (int row) { return juce::isPositiveAndBelow (row, rows.size()) ? &rows[row]->polarity : nullptr; }
juce::Button* ModRoutePopup::onButton (int row) { return juce::isPositiveAndBelow (row, rows.size()) ? &rows[row]->on : nullptr; }
juce::Button* ModRoutePopup::removeButton (int row) { return juce::isPositiveAndBelow (row, rows.size()) ? &rows[row]->remove : nullptr; }
juce::Button* ModRoutePopup::matrixButton (int row) { return juce::isPositiveAndBelow (row, rows.size()) ? &rows[row]->matrix : nullptr; }
juce::Button* ModRoutePopup::goButton (int row) { return juce::isPositiveAndBelow (row, rows.size()) ? &rows[row]->go : nullptr; }
juce::String ModRoutePopup::detailOfRow (int row) const { return juce::isPositiveAndBelow (row, rows.size()) ? rows[row]->data.detail : juce::String(); }

void ModRoutePopup::requestClose()
{
    if (onClose == nullptr) return;
    const auto callback = onClose;   // 呼んだ先がこの部品を壊しても、実行中の関数は残る
    callback();
}

void ModRoutePopup::refresh()
{
    if (editing) return;
    auto now = callbacks.rows ? callbacks.rows() : std::vector<ModRouteRow>();
    const auto same = [] (const ModRouteRow& a, const ModRouteRow& b) {
        return a.route == b.route && a.source == b.source && juce::approximatelyEqual (a.amount, b.amount) && a.on == b.on
            && a.hasPolarity == b.hasPolarity && a.bipolar == b.bipolar && a.colour == b.colour
            && a.detail == b.detail && a.polarityText == b.polarityText && a.polarityTip == b.polarityTip && a.canGoTo == b.canGoTo;
    };
    if (now.size() == all.size() && std::equal (now.begin(), now.end(), all.begin(), same)) return;
    if (now.empty())
    {
        requestClose();   // 最後のルートを消した
        return;
    }
    rebuild();
}

void ModRoutePopup::timerCallback()
{
    refresh();
    // 数値の入力を終えると、フォーカスは受け皿へ戻る。同じウィンドウの中にあるときだけ取り戻す (Escape で閉じられるように。
    // ほかのウィンドウ・ホストからは奪わない)
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    if (focused == nullptr || focused == this || isParentOf (focused) || ! isShowing()) return;
    if (focused->getTopLevelComponent() == getTopLevelComponent() && dynamic_cast<juce::TextEditor*> (focused) == nullptr) grabKeyboardFocus();
}

void ModRoutePopup::refreshSoon()
{
    // 行のボタンの処理の中からは、行を作り直さない (押したボタンを壊さない)。メッセージの次の回で読み直す
    juce::Component::SafePointer<ModRoutePopup> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->refresh(); });
}

void ModRoutePopup::rebuild()
{
    all = callbacks.rows ? callbacks.rows() : std::vector<ModRouteRow>();
    pageIndex = juce::jlimit (0, numPages() - 1, pageIndex);
    shown.clear();
    for (int i = pageIndex * rowsPerPage; i < static_cast<int> (all.size()) && static_cast<int> (shown.size()) < rowsPerPage; ++i)
        shown.push_back (all[static_cast<size_t> (i)]);
    // 列は、全部のページで同じにする (ページを送っても、ボタンの場所が動かない)
    wide = anyGo = anyPolarity = widePolarity = false;
    for (const auto& r : all)
    {
        wide = wide || r.detail.isNotEmpty();
        anyGo = anyGo || (r.canGoTo && callbacks.goTo != nullptr);
        anyPolarity = anyPolarity || r.hasPolarity;
        widePolarity = widePolarity || r.polarityText.length() > 3;
    }
    wide = wide || anyGo;
    rows.clear();
    for (const auto& r : shown) addAndMakeVisible (rows.add (new Row (*this, r)));
    // 行は、画面に入る前に作られることがある。値の欄 (スライダーの中のラベル) が既定の色のままにならないように、
    // 画面に入っているときは、製品のテーマの色を当て直す (明るいテーマで白い字にならない。M5.1)
    if (getParentComponent() != nullptr)
        for (auto* row : rows) row->sendLookAndFeelChange();
    prev.setVisible (numPages() > 1);
    next.setVisible (numPages() > 1);
    prev.setEnabled (pageIndex > 0);
    next.setEnabled (pageIndex < numPages() - 1);
    place();
    repaint();
}

void ModRoutePopup::place()
{
    const auto area = getLocalBounds().reduced (8);
    const int width = juce::jmin (wide ? popupWideWidth : popupWidth, area.getWidth());
    const int height = juce::jmin (area.getHeight(), popupPad * 2 + popupTitle + static_cast<int> (shown.size()) * rowHeight + 6 + popupFooter);
    // ノブの下。入らなければ上。左右はノブの中央に合わせて、エディターの中に収める
    int y = anchor.getBottom() + 6;
    if (y + height > area.getBottom()) y = anchor.getY() - 6 - height;
    y = juce::jlimit (area.getY(), juce::jmax (area.getY(), area.getBottom() - height), y);
    const int x = juce::jlimit (area.getX(), juce::jmax (area.getX(), area.getRight() - width), anchor.getCentreX() - width / 2);
    card = { x, y, width, height };

    auto r = card.reduced (popupPad);
    r.removeFromTop (popupTitle);
    for (auto* row : rows) row->setBounds (r.removeFromTop (rowHeight));
    auto footer = card.reduced (popupPad).removeFromBottom (popupFooter).withTrimmedTop (4);
    close.setBounds (footer.removeFromRight (72));
    if (prev.isVisible())
    {
        prev.setBounds (footer.removeFromLeft (30));
        footer.removeFromLeft (4);
        next.setBounds (footer.removeFromLeft (30));
    }
}

void ModRoutePopup::resized() { place(); }

void ModRoutePopup::parentHierarchyChanged()
{
    if (getParentComponent() != nullptr) sendLookAndFeelChange();   // 製品のテーマの色を、作ってあった行にも当てる
}

void ModRoutePopup::parentSizeChanged()
{
    if (auto* p = getParentComponent()) setBounds (p->getLocalBounds());
}

void ModRoutePopup::paint (juce::Graphics& g)
{
    const auto& tok = themeOf (*this);
    g.fillAll (juce::Colours::black.withAlpha (0.25f));
    const auto box = card.toFloat();
    g.setColour (tok.panelRaised);
    g.fillRoundedRectangle (box, tok.controlRadius + 2.0f);
    g.setColour (tok.accent.withAlpha (0.7f));
    g.drawRoundedRectangle (box.reduced (0.5f), tok.controlRadius + 2.0f, 1.0f);
    auto head = card.reduced (popupPad).removeFromTop (popupTitle);
    g.setColour (tok.text);
    g.setFont (tok.font (14.0f, true));
    g.drawText (title, head.withTrimmedBottom (4), juce::Justification::centredLeft, true);
    g.setColour (tok.textSecondary);
    g.setFont (tok.font (12.0f, false));
    const int total = static_cast<int> (all.size());
    juce::String countText = juce::String (total) + (total == 1 ? " route" : " routes");
    if (numPages() > 1) countText << "  (page " << (pageIndex + 1) << " / " << numPages() << ")";
    g.drawText (countText, head.withTrimmedBottom (4), juce::Justification::centredRight, false);
}

bool ModRoutePopup::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey) return false;   // ほかのキーは、これまでどおりホストのもの
    requestClose();
    return true;
}

void ModRoutePopup::mouseDown (const juce::MouseEvent& e)
{
    if (! card.contains (e.getPosition())) requestClose();
}

ModRoutePopup* ModRoutePopupLauncher::show (juce::Component& parent, juce::Rectangle<int> anchorInParent, const juce::String& title, ModRoutePopup::Callbacks callbacks)
{
    close();
    if (callbacks.rows == nullptr || callbacks.rows().empty()) return nullptr;
    popup = std::make_unique<ModRoutePopup> (title, anchorInParent, std::move (callbacks));
    juce::WeakReference<ModRoutePopupLauncher> weak (this);
    popup->onClose = [weak] { if (weak != nullptr) weak->close(); };
    parent.addAndMakeVisible (*popup);
    popup->setBounds (parent.getLocalBounds());
    popup->toFront (false);
    if (popup->isShowing()) popup->grabKeyboardFocus();
    return popup.get();
}

void ModRoutePopupLauncher::close() { popup.reset(); }

// ============================================================================ source chip badge
namespace modChipBadge
{
namespace
{
constexpr float badgeHeight = 13.0f;
float badgeWidth (int count) { return count > 99 ? 24.0f : (count > 9 ? 19.0f : 14.0f); }
} // namespace

juce::String text (int count) { return count > 99 ? juce::String ("99+") : juce::String (juce::jmax (0, count)); }

juce::Rectangle<float> bounds (juce::Rectangle<int> chip, int count)
{
    if (count <= 0 || chip.isEmpty()) return {};
    const float w = juce::jmin (badgeWidth (count), static_cast<float> (chip.getWidth()));
    const float h = juce::jmin (badgeHeight, static_cast<float> (chip.getHeight()));
    return { static_cast<float> (chip.getRight()) - w - 2.0f, static_cast<float> (chip.getY()) + 2.0f, w, h };
}

juce::Rectangle<int> hitArea (juce::Rectangle<int> chip, int count)
{
    if (count <= 0 || chip.isEmpty()) return {};
    // 印より広く: チップの右端の、高さいっぱい。ただし、チップの半分を超えない (本体のクリックとドラッグの場所を残す)
    const int w = juce::jmin (juce::jmax (24, juce::roundToInt (badgeWidth (count)) + 10), chip.getWidth() / 2);
    return chip.withLeft (chip.getRight() - w);
}

bool hit (juce::Rectangle<int> chip, int count, juce::Point<int> pos) { return hitArea (chip, count).contains (pos); }

bool isClick (const juce::MouseEvent& mouseUp) { return ! mouseUp.mouseWasDraggedSinceMouseDown() && ! mouseUp.mods.isPopupMenu(); }

void paint (juce::Graphics& g, juce::Rectangle<int> chip, int count, juce::Colour colour, const Theme& tok, bool hover, bool pressed)
{
    const auto box = bounds (chip, count);
    if (box.isEmpty()) return;
    const float radius = box.getHeight() * 0.5f;
    g.setColour (tok.panelRaised);
    g.fillRoundedRectangle (box.expanded (1.0f), radius + 1.0f);
    g.setColour (pressed ? colour.darker (0.25f) : (hover ? colour.brighter (0.35f) : colour));
    g.fillRoundedRectangle (box, radius);
    g.setColour (tok.onAccent);
    g.setFont (tok.font (9.5f, true));
    g.drawText (text (count), box, juce::Justification::centred, false);
}
} // namespace modChipBadge

// ============================================================================ jump highlight
class ModJumpHighlight::Overlay final : public juce::Component
{
public:
    explicit Overlay (juce::Colour c) : colour (c)
    {
        setInterceptsMouseClicks (false, false);
        setWantsKeyboardFocus (false);
    }
    void paint (juce::Graphics& g) override
    {
        const auto& tok = themeOf (*this);
        const auto box = getLocalBounds().toFloat().reduced (1.5f);
        g.setColour (colour.withAlpha (0.16f * alpha));
        g.fillRoundedRectangle (box, tok.controlRadius + 2.0f);
        g.setColour (colour.withAlpha (alpha));
        g.drawRoundedRectangle (box, tok.controlRadius + 2.0f, 2.0f);
    }
    juce::Colour colour;
    float alpha = 1.0f;
};

ModJumpHighlight::~ModJumpHighlight() { stop(); }

void ModJumpHighlight::stop()
{
    stopTimer();
    overlay.reset();
    aimed = nullptr;
    elapsedMs = 0;
}

void ModJumpHighlight::flash (juce::Component& target, juce::Colour colour)
{
    stop();
    auto* parent = target.getParentComponent();
    if (parent == nullptr) return;
    aimed = &target;
    auto box = std::make_unique<Overlay> (colour);
    parent->addAndMakeVisible (*box);
    box->setBounds (target.getBounds().expanded (3).getIntersection (parent->getLocalBounds()));
    box->toFront (false);
    overlay = std::move (box);
    startTimer (40);
}

void ModJumpHighlight::timerCallback() { step (40); }
void ModJumpHighlight::advanceForTests (int ms) { step (ms); }

void ModJumpHighlight::step (int ms)
{
    if (overlay == nullptr) return;
    elapsedMs += ms;
    auto* target = aimed.getComponent();
    if (target == nullptr || elapsedMs >= durationMs || target->getParentComponent() != overlay->getParentComponent())
    {
        stop();
        return;
    }
    // 対象が動いたら (ウィンドウの大きさの変更)、付いていく。前半ははっきり、後半でなだらかに消える
    overlay->setBounds (target->getBounds().expanded (3).getIntersection (target->getParentComponent()->getLocalBounds()));
    const float t = static_cast<float> (elapsedMs) / static_cast<float> (durationMs);
    static_cast<Overlay*> (overlay.get())->alpha = t < 0.5f ? 1.0f : juce::jmax (0.0f, 2.0f * (1.0f - t));
    overlay->repaint();
}

// ============================================================================ drag and drop
namespace modSourceDrag
{
juce::var description (const juce::String& prefix, const juce::String& sourceKey) { return prefix + sourceKey; }

std::optional<juce::String> sourceKey (const juce::var& description, const juce::String& prefix)
{
    if (! description.isString()) return std::nullopt;
    const auto text = description.toString();
    if (prefix.isEmpty() || ! text.startsWith (prefix) || text.length() == prefix.length()) return std::nullopt;
    return text.substring (prefix.length());
}
} // namespace modSourceDrag

void drawDropHint (juce::Graphics& g, juce::Rectangle<float> area, DropHint hint, juce::Colour accent, juce::Colour background, const DropHintStyle& style)
{
    if (hint == DropHint::accepts)
    {
        g.setColour (accent.withAlpha (style.acceptAlpha));
        g.drawRoundedRectangle (area, style.cornerRadius, style.acceptStroke);
    }
    else if (hint == DropHint::refuses)
    {
        g.setColour (background.withAlpha (style.refuseAlpha));
        g.fillRoundedRectangle (area, style.cornerRadius);
    }
}

void DropHintSet::set (const juce::String& sourceKey, std::vector<Target> targets)
{
    key = sourceKey;
    list = std::move (targets);
    hover = nullptr;
}

void DropHintSet::clear()
{
    key = {};
    list.clear();
    hover = nullptr;
}

const DropHintSet::Target* DropHintSet::find (const juce::Component& c) const
{
    for (const auto& t : list)
        if (t.component.getComponent() == &c) return &t;
    return nullptr;
}

DropHint DropHintSet::hintFor (const juce::Component& c) const
{
    if (! active()) return DropHint::none;
    const auto* t = find (c);
    return t == nullptr ? DropHint::none : (t->problem.isEmpty() ? DropHint::accepts : DropHint::refuses);
}

std::optional<juce::String> DropHintSet::problemFor (const juce::Component& c) const
{
    const auto* t = find (c);
    return t == nullptr ? std::nullopt : std::optional<juce::String> (t->problem);
}

bool DropHintSet::updateHovered (juce::Component& container, juce::Point<int> pos)
{
    juce::Component* over = nullptr;
    if (active())
        for (auto* c = container.getComponentAt (pos); c != nullptr && c != &container && over == nullptr; c = c->getParentComponent())
            if (find (*c) != nullptr) over = c;
    if (over == hover.getComponent()) return false;
    hover = over;
    return true;
}
} // namespace cheebow::audio::ui
