/***************************************************************************
 *   Copyright (C) 2021 by Santiago González                               *
 *                                                                         *
 *   License: AGPL-3.0                                                     *
 *                                                                         *
 ***( see copyright.txt file at root folder )*******************************/

#pragma once

class MAINMODULE_EXPORT Updatable
{
    public:
        Updatable();
        ~Updatable();

        virtual void updateStep(){;}
};
