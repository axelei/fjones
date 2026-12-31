"""The 8.3 names of the data files (docs/MODS.md): plain DOS has no longer ones.

The art and sound scripts think in long names ("gob_walk1_4", "firebarrel")
and write the short ones: short_path() on every path under data/.
"""
import re
from pathlib import Path

DATA = Path(__file__).resolve().parent.parent / "data"

anim = {'walk': 'w', 'attack': 'a', 'idle': 'i', 'die': 'd', 'spit': 's'}
fixed = {
 # sprites
 'deadtree2':'dedtree2','firebarrel':'firebarl','gravecross':'gravecrs','skullpole':'skulpole','tombstone':'tombston',
 'dc_arrow1':'dcarrow1','dc_blood1':'dcblood1','dc_blood2':'dcblood2','dc_bullets1':'dcbullt1','dc_button':'dcbuttn',
 'dc_button_on':'dcbuttn2','dc_crack1':'dccrack1','dc_crack2':'dccrack2','dc_exitsign1':'dcexit1','dc_fusebox1':'dcfuse1',
 'dc_graffiti1':'dcgraf1','dc_graffiti2':'dcgraf2','dc_handprint':'dchand','dc_hazard1':'dchazrd1','dc_lever':'dclever','dc_lever_on':'dclever2',
 'dc_poster1':'dcpostr1','dc_scorch1':'dcscrch1','dc_skull1':'dcskull1','dc_smash1':'dcsmash1','dc_stain1':'dcstain1','dc_stain2':'dcstain2',
 'mk_chicken1':'mkchikn1','mk_chicken2':'mkchikn2','mk_feather':'mkfeathr','mk_flycase':'mkflycas','mk_flyshell':'mkflyshl',
 'p_backpack':'pbackpak','p_berserk':'pberserk','p_blucard':'pblucard','p_glaunch':'pglaunch','p_grenades':'pgrenads',
 'p_lifeforce':'plifefrc','p_megaarm':'pmegaarm','p_plasgun':'pplasgun','p_redcard':'predcard','p_yelcard':'pyelcard',
 'w_flamingo':'wflaming','w_glflash':'wglflash','w_hydrant':'whydrant','w_newsbox':'wnewsbox','w_pistol2':'wpistol2',
 'w_plasflash':'wplsflsh','w_smgflash':'wsmgflsh','w_tombstone':'wtombstn','w_trashcan':'wtrashcn',
 # textures (on and off, as Doom's SW1/SW2)
 'computer1':'computr1','concrete1':'concret1',
 # translations
 'turretgreen':'turgreen','turretred':'turred',
 # other
 'pcspeaker':'pcspkr',
}
for k in ('brick','conc','metal','stone','tech'):
    for p in ('bt','sw'):
        fixed[p+k] = p+'1'+k
        fixed[p+k+'_on'] = p+'2'+k
words = {'barrel_explode':'barlexpl','break_glass':'brkglass','break_metal':'brkmetal','break_wood':'brkwood','wall_break':'brkwall',
 'door_close':'doorclos','door_open':'dooropen','exit_switch':'exitsw','floor_move':'flrmove','floor_stop':'flrstop',
 'lift_start':'liftstrt','lift_stop':'liftstop','glauncher':'glfire','glauncher_load':'glload','grenade_bounce':'grenbnc',
 'grenade_explode':'grenexpl','item_pickup':'getitem','key_pickup':'getkey','treasure_pickup':'gettreas','weapon_pickup':'getweapn',
 'knife_hit':'knfhit','knife_swing':'knfswing','knife_wall':'knfwall','menu_back':'menuback','menu_change':'menuchg',
 'menu_move':'menumove','menu_open':'menuopen','menu_select':'menusel','plasma_hit':'plashit','player_death':'pldeath',
 'player_pain':'plpain','shotgun_pump':'sgpump',
 'vo_berserk':'vberserk','vo_bossdead':'vbossded','vo_done10':'vdone10','vo_launcher':'vlaunchr','vo_lifeforce':'vlifefrc'}
mon = {'beast':'bst','cop':'cop','cyborg':'cyb','demon':'dmn','dog':'dog','gazer':'gaz','goblin':'gob','zombie':'zom'}
event = {'active':'act','attack':'atk','claw':'claw','death':'death','pain':'pain','sight':'sight','spit':'spit','throw':'throw'}

def short(stem):
    """The file name (no extension) for what the scripts call `stem`."""
    if stem in fixed: return fixed[stem]
    if stem.endswith("_on"): return short(stem[:-3]) + "2"  # (a switch, on)
    if stem in words: return words[stem]
    m = re.fullmatch(r'([a-z]+)_(walk|attack|idle|die|spit)(\d)(?:_(\d))?', stem)
    if m: return m[1] + anim[m[2]] + m[3] + (m[4] or '')
    m = re.fullmatch(r'([a-z]+)_([a-z]+)', stem)
    if m and m[1] in mon and m[2] in event: return mon[m[1]] + event[m[2]]
    if stem.startswith('vo_'): return 'v' + stem[3:]
    if re.match(r'(dc|mk|mid|w|p|i)_', stem): return stem.replace('_', '', 1)
    return stem.replace('_', '')



def short_path(path):
    """`path` with its file named as the game looks for it, if it is one of the
    game's (under data/): the scripts' sources, under art/, keep their names."""
    path = Path(path)
    if not path.resolve().is_relative_to(DATA):
        return path
    return path.with_name(short(path.stem) + path.suffix)
