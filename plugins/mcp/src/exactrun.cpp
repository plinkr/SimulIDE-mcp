/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#include "exactrun.h"

#include "simulator.h"

ExactRun::ExactRun()
        : eElement( "mcp-exactrun" )
        , m_state( idle )
        , m_time( 0 )
        , m_target( 0 )
{
}

void ExactRun::start( uint64_t ps )
{
    Simulator::self()->addToElementList( this );    // Each circuit has a new Simulator
    Simulator::self()->addToUpdateList( this );
    m_time   = ps;
    m_target = 0;
    m_state  = requested;   // A previous event is cancelled in updateStep(), not while the solver is running
}

void ExactRun::schedule()
{
    m_target = Simulator::self()->circTime()+m_time;
    m_state  = running;
    Simulator::self()->addEventAt( m_target, this );
}

void ExactRun::stamp()
{
    if( m_state == requested ) schedule();
    else                       m_state = idle;  // From a simulation that was stopped
}

void ExactRun::runEvent()
{
    m_state = reached;

    // Any state below SIM_RUNNING stops the solver as soon as this time is solved. If it is SIM_WAITING,
    // the GUI thread is waiting for the solver and it will overwrite the state: updateStep() pauses then.
    if( Simulator::self()->simState() == SIM_RUNNING ) Simulator::self()->pauseSim();
}

void ExactRun::updateStep()
{
    Simulator* sim = Simulator::self();
    if( sim->simState() < SIM_PAUSED ) return;

    if( m_state == requested )
    {
        sim->cancelEvents( this );
        schedule();
        sim->resumeSim();
    }
    else if( m_state == reached )
    {
        sim->pauseSim();
        m_state = idle;
    }
}
