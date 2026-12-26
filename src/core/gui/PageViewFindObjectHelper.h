/*
 * Xournal++
 *
 * Helper classes to find / select objects
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

// No include needed, this is included after PageView.h

#include <iterator>  // for distance
#include <optional>
#include <shared_mutex>

#include "control/AudioController.h"
#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/interaction/ElementInteraction.h"
#include "control/interaction/PickAt.h"
#include "control/layer/LayerController.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "gui/PageView.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "util/safe_casts.h"

#include "XournalView.h"

class BaseSelectObject {
public:
    BaseSelectObject(XojPageView* view): view(view) {}

    virtual ~BaseSelectObject() = default;

public:
    bool findAt(double x, double y, bool multiLayer = false, bool clearSelection = true) {
        this->x = x;
        this->y = y;

        Control* ctrl = this->view->getXournal()->getControl();

        if (clearSelection) {
            ctrl->clearSelection();
        }

        std::shared_lock lock(*ctrl->getDocument());
        if (multiLayer) {
            const auto& layers = this->view->getPage()->getLayers();
            for (auto l = layers.rbegin(); l != layers.rend(); l++) {
                if (checkLayer(*l)) {
                    ctrl->getLayerController()->switchToLay(as_unsigned(std::distance(l, layers.rend())));
                    return true;
                }
            }
            return false;
        } else {
            Layer* layer = this->view->getPage()->getSelectedLayer();
            return checkLayer(layer);
        }
    }

protected:
    virtual bool checkLayer(const Layer* l) = 0;

protected:
    XojPageView* view{};
    double x{0};
    double y{0};
};

class SelectObject {
public:
    explicit SelectObject(XojPageView* view): view(view) {}

    /// Looks for the element a click at (x, y) picks (xoj::interaction::pickAt). A multi-layer search makes the
    /// element's layer the active one. Without clearSelection, the click goes through what is selected already.
    bool findAt(double x, double y, bool multiLayer = false, bool clearSelection = true) {
        Control* ctrl = this->view->getXournal()->getControl();
        if (clearSelection) {
            ctrl->clearSelection();
        }

        std::shared_lock lock(*ctrl->getDocument());
        auto layers = xoj::interaction::pickLayers(*this->view->getPage(), multiLayer);
        const EditSelection* selection = this->view->getXournal()->getSelection();
        if (const auto selected = selection ? selection->getHiddenElements(this->view->getPage()) : nullptr) {
            for (auto& layer: layers) {
                std::erase_if(layer.elements, [&](const Element* e) { return selected->hides(e); });
            }
        }
        const xoj::interaction::HitContext ctx{view->getXournal()->getZoom(), ctrl->getToolHandler()->getToolType(),
                                               xoj::interaction::HitPurpose::Pick};
        const auto picked = xoj::interaction::pickAt(layers, x, y, ctx);
        if (!picked) {
            return false;
        }
        this->match = picked.element;
        if (multiLayer) {
            ctrl->getLayerController()->switchToLay(layers[picked.layer].layerId);
        }
        return true;
    }

    bool at(double x, double y, bool multiLayer = false) {
        findAt(x, y, multiLayer);

        if (match) {
            Control* ctrl = view->getXournal()->getControl();
            auto sel = SelectionFactory::createFromElementOnActiveLayer(ctrl, view->getPage(), view, match);
            view->xournal->setSelection(sel.release());
            view->repaintPage();
            return true;
        }

        return false;
    }

    bool atAggregate(double x, double y) {
        EditSelection* previousSelection = view->getXournal()->getSelection();
        xoj_assert(previousSelection);

        findAt(x, y, false, false);
        if (match) {
            auto sel = SelectionFactory::addElementsFromActiveLayer(view->getXournal()->getControl(), previousSelection,
                                                                    {InsertionPositionRef(match)});
            view->getXournal()->setSelection(sel.release());
            view->repaintPage();

            return true;
        }
        return false;
    }

    const Element* getMatch() const { return match; }

private:
    XojPageView* view;
    const Element* match = nullptr;
};

class PlayObject: public BaseSelectObject {
public:
    PlayObject(XojPageView* view): BaseSelectObject(view), playbackStatus() {}

    ~PlayObject() override = default;

    struct Status {
        bool success;
        fs::path filename;
    };

    std::optional<Status> playbackStatus;

public:
    bool at(double x, double y, bool multiLayer = false) { return findAt(x, y, multiLayer); }

protected:
    static constexpr double ACTION_RADIUS = 15.;

    /// Plays every element of the layer that are closer than ACTION_RADIUS
    bool checkLayer(const Layer* l) override {
        bool found = false;
        for (auto&& e: l->getElementsView()) {
            if (auto* audio = dynamic_cast<const AudioContent*>(e); audio) {
                // First perform a rough check to avoid expensive calls to Stroke::distanceTo()
                if (e->intersectsArea(x - ACTION_RADIUS, y - ACTION_RADIUS, 2. * ACTION_RADIUS, 2. * ACTION_RADIUS)) {
                    double d = e->distanceTo(x, y);
                    if (d < ACTION_RADIUS) {
                        found = playElement(audio) || found;
                    }
                }
            }
        }
        return found;
    }

    bool playElement(const AudioContent* s) {
#ifdef ENABLE_AUDIO
        size_t ts = s->getTimestamp();

        if (auto fn = s->getPlaybackFile(view->settings->getAudioFolder()); !fn.empty()) {
            auto* audioController = view->getXournal()->getControl()->getAudioController();
            if (!audioController) {
                g_warning("Audio has been disabled");
                return false;
            }
            bool success = audioController->startPlayback(fn, (unsigned int)ts);
            playbackStatus = {success, std::move(fn)};
            return success;
        }
#else
        g_warning("Audio support was disabled at compile time");
#endif
        return false;
    }
};
