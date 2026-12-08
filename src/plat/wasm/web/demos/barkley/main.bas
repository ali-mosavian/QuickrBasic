' The game's main loop.
defint A-Z
option explicit

from engine.video import AllotStore, BarInk, CloseScreen
from engine.video import CountFrame
from engine.video import DrawRate, Flip, LoadDone, LoadPart
from engine.video import OpenScreen
from engine.input import Poll
from engine.clock import Clock, Elapsed, Pace, Steps, STEPT
from engine.audio import AllotDeck, FeedSong, PickSong
from engine.datafile import NameData
from barkley.model.hero import Hero, Pad
from barkley.model.game import Cue, Game, INTRO, Loose, NCUE, NLOOSE
from barkley.model.game import NPART, Part
from barkley.model.world import World
from barkley.model.kinds import LoadKinds
from barkley.model.images import NIMG
from barkley.model.level import ZONES
from barkley.assets.store import BuildArt
from barkley.assets.tunes import LoadSongs, SongFor, Sudden
from barkley.assets.palette import AllotTones, CWHITE
from barkley.world.terrain.ground import LoadTables
from barkley.world.level import AllotGround, AllotLevel
from barkley.stage.scene import Render
from barkley.control.keys import ReadPad
from barkley.flow.save import LoadSave
from barkley.flow.intro import IntroDraw, IntroOver, StartIntro
from barkley.flow.states import GoStage, ResetWorld, Tick

' The start's load in parts, each its share of the bar: as
' timed on a 486, the pictures every zone shows (10 s), the
' intro's zone's (9 s), then the tunes and the save.
const PART_ART = .51
const PART_ZONE = .47
const PART_REST = .02

' Set up, then read input, step in fixed ticks and draw,
' till Esc on the title.
' The World's parts named and sized by their owners.
sub Allot (wd as World)
    ' where its tunes, its levels and its kinds start, then
    ' its pictures
    NameData wd.dat, "CHARLIE.DAT", "CHARLIE.DAT, the game's " + _
        "pictures and tunes, must be beside CHARLIE.BAS."
    NameData wd.mu.dat, wd.dat.path, wd.dat.lack
    NameData wd.art.dat, wd.dat.path, wd.dat.lack
    AllotLevel wd.lv
    AllotGround wd.gr
    AllotStore wd.art, NIMG, ZONES
    AllotTones wd.tn
    AllotDeck wd.mu
end sub

sub Main (wd as World)
    dim g as Game, p as Hero, k as Pad
    dim lo(NLOOSE - 1) as Loose, pt(NPART - 1) as Part
    dim cu(NCUE) as Cue
    dim now as single, last as single, c as Clock, n as integer

    OpenScreen wd.art
    BarInk wd.art, CWHITE
    LoadPart wd.art, PART_ART
    LoadTables wd.lv
    BuildArt wd.art, wd.tn
    LoadKinds wd.kinds, wd.dat
    LoadPart wd.art, PART_ZONE
    StartIntro wd, g, cu()
    LoadPart wd.art, PART_REST
    LoadSongs wd.mu
    LoadSave wd.se
    LoadDone wd.art

    last = timer
    c.span = STEPT

    do
        ' the keys, read once a frame: Flip waits for the
        ' screen's next (with no display, the next look)
        Poll wd.kb
        now = timer
        Pace Elapsed!(last, now), c
        last = now
        ReadPad wd.kb, wd.mu, k
        ' a picture for each step; a frame between two shows
        ' the last again
        n = Steps%(c)

        if n = 0 then
            Flip
            continue do
        end if

        do while n
            Advance wd, g, p, k, lo(), pt(), cu()
            n = n - 1
        loop

        PickSong wd.mu, SongFor%(g), Sudden%(wd.se, g)
        FeedSong wd.mu, wd.se.ticks

        if g.mode = INTRO then
            IntroDraw wd, g, p, cu()
        else
            Render wd, g, p, lo(), pt()
        end if

        CountFrame wd.art
        DrawRate wd.art, CWHITE
        Flip
    loop until g.quitting

    CloseScreen
end sub

' A step: of the intro, and on to the title once it is over;
' else of the game.
sub Advance ( _
    wd as World, _
    g as Game, _
    p as Hero, _
    k as Pad, _
    lo() as Loose, _
    pt() as Part, _
    cu() as Cue _
)
    if g.mode <> INTRO then
        Tick wd, g, p, k, lo(), pt()
        exit sub
    end if

    if IntroOver%(wd, g, k, cu()) = 0 then exit sub

    if wd.se.scene_next = 0 then
        ResetWorld wd, 0, g, p, lo(), pt()
        exit sub
    end if

    GoStage wd, wd.se.scene_next, g, p, lo(), pt()
    wd.se.scene_next = 0
end sub
