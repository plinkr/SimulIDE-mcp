/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#pragma once

#include <cstdint>

#include "e-element.h"
#include "updatable.h"

// Runs the simulation for an exact time and pauses it. It is a circuit element
// without pins, with an event at the moment to stop.
class ExactRun : public eElement, public Updatable
{
    public:
        ExactRun();

        // Takes effect in the next frame, or when the simulation starts if it is
        // stopped. With 0, it pauses as soon as everything is solved.
        void start( uint64_t ps );
        bool finished() { return m_state == idle; }
        uint64_t target() { return m_target; }  // Circuit time, 0 until it takes effect

        virtual void stamp() override;          // Simulation starting
        virtual void runEvent() override;       // In the solver thread
        virtual void updateStep() override;     // In the GUI thread, with the solver thread stopped

    private:
        void schedule();

        enum state_t{ idle, requested, running, reached };
        volatile state_t m_state;
        uint64_t m_time;
        uint64_t m_target;
};
