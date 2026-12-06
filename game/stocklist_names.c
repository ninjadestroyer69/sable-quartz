/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Written by tools/stocklist.py from a clean rFactor 1.255 installation: the names of its folders and files
   under rFm, GameData\Vehicles, GameData\Locations and GameData\Talent (290 folders, 2063 files). Names only,
   never a byte of a game file (game/stocklist.h; AGENTS.md, "Clean room"). Do not edit: write it again with the tool. */
#include "stocklist.h"

/* Each file's name, its folder's together, by name in ASCII capitals. */
const char *const k_stock_files[] = {
    /* GameData/Locations */
    "commonmaps.mas", "terrain.tdf",
    /* GameData/Locations/Barcelona */
    "Barcelona.mas", "Barcelona.tdf", "Barcelona_Maps.mas",
    /* GameData/Locations/Barcelona/Barcelona_GP */
    "Barcelona_GP.AIW", "Barcelona_GP.cam", "Barcelona_GP.gdb", "Barcelona_GP.SCN", "Barcelona_GPmini.tga",
    "Barcelona_GPThmb.tga", "Barcelona_GP_loading.jpg",
    /* GameData/Locations/Brianza */
    "Brianza.mas", "Brianza.tdf", "BrianzaMaps.mas", "BrianzaShadows.mas",
    /* GameData/Locations/Brianza/Brianza_Full */
    "Brianza_Full.AIW", "Brianza_Full.cam", "Brianza_Full.gdb", "Brianza_Full.MAS", "Brianza_Full.SCN",
    "Brianza_Fullmini.tga", "Brianza_FullThmb.tga", "Brianza_Full_loading.jpg",
    /* GameData/Locations/Brianza/Brianza_HistA */
    "Brianza_HistA.AIW", "Brianza_HistA.cam", "Brianza_HistA.gdb", "Brianza_HistA.MAS", "Brianza_HistA.SCN",
    "Brianza_HistAmini.tga", "Brianza_HistAThmb.tga", "Brianza_HistA_loading.jpg",
    /* GameData/Locations/Brianza/Brianza_HistB */
    "Brianza_HistB.AIW", "Brianza_HistB.cam", "Brianza_HistB.gdb", "Brianza_HistB.MAS", "Brianza_HistB.SCN",
    "Brianza_HistBmini.tga", "Brianza_HistBThmb.tga", "Brianza_HistB_loading.jpg",
    /* GameData/Locations/Brianza/Brianza_ItalianGP */
    "BrianzaIGP.MAS", "Brianza_ItalianGP.AIW", "Brianza_ItalianGP.cam", "Brianza_ItalianGP.gdb",
    "Brianza_ItalianGP.SCN", "Brianza_ItalianGPmini.tga", "Brianza_ItalianGPThmb.tga",
    "Brianza_ItalianGP_loading.jpg",
    /* GameData/Locations/Brianza/Brianza_JR */
    "Brianza_JR.AIW", "Brianza_JR.cam", "Brianza_JR.gdb", "Brianza_JR.MAS", "Brianza_JR.SCN", "Brianza_JRmini.tga",
    "Brianza_JRThmb.tga", "Brianza_JR_loading.jpg",
    /* GameData/Locations/Brianza/Brianza_Oval */
    "Brianza_Oval.AIW", "Brianza_Oval.cam", "Brianza_Oval.gdb", "Brianza_Oval.MAS", "Brianza_Oval.SCN",
    "Brianza_Ovalmini.tga", "Brianza_OvalThmb.tga", "Brianza_Oval_loading.jpg",
    /* GameData/Locations/Essington */
    "Essington_Long.mas", "Essington_Long_maps.mas",
    /* GameData/Locations/Essington/Essington_Long */
    "ESSINGTON_LONG.AIW", "ESSINGTON_LONG.cam", "ESSINGTON_LONG.gdb", "ESSINGTON_LONG.SCN", "ESSINGTON_LONGmini.tga",
    "ESSINGTON_LONGThmb.tga", "ESSINGTON_LONG_loading.jpg",
    /* GameData/Locations/Jacksonville */
    "JACKSONVILLE.mas", "JACKSONVILLE_MAPS.MAS",
    /* GameData/Locations/Jacksonville/Jacksonville500 */
    "Jacksonville500.AIW", "Jacksonville500.cam", "Jacksonville500.gdb", "Jacksonville500.SCN",
    "Jacksonville500mini.tga", "Jacksonville500Thmb.tga", "Jacksonville500_Loading.jpg",
    /* GameData/Locations/Jiading */
    "Jiading.mas", "Jiading.tdf", "Jiading_Maps.mas", "Jiading_Sponsors.mas",
    /* GameData/Locations/Jiading/China_West_Long */
    "China_West_Long.AIW", "China_West_Long.cam", "China_West_Long.gdb", "China_West_Long.SCN",
    "China_West_Longmini.tga", "China_West_LongThmb.tga", "China_West_Long_loading.jpg",
    /* GameData/Locations/Jiading/China_West_Short */
    "China_West_Short.AIW", "China_West_Short.cam", "China_West_Short.gdb", "China_West_Short.SCN",
    "China_West_Shortmini.tga", "China_West_ShortThmb.tga", "China_West_Short_loading.jpg",
    /* GameData/Locations/Jiading/Chinese_GP */
    "Chinese_GP.AIW", "Chinese_GP.cam", "Chinese_GP.gdb", "Chinese_GP.SCN", "Chinese_GPmini.tga",
    "Chinese_GPThmb.tga", "Chinese_GP_loading.jpg",
    /* GameData/Locations/Joesville */
    "JoesVille_Speedway.mas", "Joesville_Speedway.tdf", "JoesVille_Speedway_map.mas",
    /* GameData/Locations/Joesville/JoesVille_Speedway */
    "Joesville_Speedway.AIW", "Joesville_Speedway.cam", "Joesville_Speedway.gdb", "Joesville_Speedway.scn",
    "Joesville_Speedwaymini.tga", "Joesville_SpeedwayThmb.tga", "Joesville_Speedway_loading.jpg",
    /* GameData/Locations/Lienz */
    "Lienz.mas", "Lienz.tdf", "Lienz_Maps.mas", "sky01.dds",
    /* GameData/Locations/Lienz/Lienz_24H */
    "Lienz_24H.AIW", "Lienz_24H.cam", "Lienz_24H.gdb", "Lienz_24H.mas", "Lienz_24H.SCN", "Lienz_24Hmini.tga",
    "Lienz_24HThmb.tga", "Lienz_24H_loading.jpg",
    /* GameData/Locations/Lienz/Lienz_Foothills */
    "Lienz_FH.MAS", "Lienz_Foothills.AIW", "Lienz_Foothills.cam", "Lienz_Foothills.gdb", "Lienz_Foothills.SCN",
    "Lienz_Foothillsmini.tga", "Lienz_FoothillsThmb.tga", "Lienz_Foothills_loading.jpg",
    /* GameData/Locations/Lienz/Lienz_GP */
    "Lienz_GP.AIW", "Lienz_GP.cam", "Lienz_GP.gdb", "Lienz_GP.MAS", "Lienz_GP.SCN", "Lienz_GPmini.tga",
    "Lienz_GPThmb.tga", "Lienz_GP_loading.jpg",
    /* GameData/Locations/Lienz/Lienz_InnerCity */
    "Lienz_IC.MAS", "Lienz_InnerCity.AIW", "Lienz_InnerCity.cam", "Lienz_InnerCity.gdb", "Lienz_InnerCity.SCN",
    "Lienz_InnerCitymini.tga", "Lienz_InnerCityThmb.tga", "Lienz_InnerCity_loading.jpg",
    /* GameData/Locations/Lienz/Lienz_MiniGP */
    "Lienz_MiniGP.AIW", "Lienz_MiniGP.cam", "Lienz_MiniGP.gdb", "Lienz_MiniGP.MAS", "Lienz_MiniGP.SCN",
    "Lienz_MiniGPmini.tga", "Lienz_MiniGPThmb.tga", "Lienz_MiniGP_loading.jpg",
    /* GameData/Locations/Lienz/Lienz_RHC */
    "Lienz_RHC.AIW", "Lienz_RHC.cam", "Lienz_RHC.gdb", "Lienz_RHC.mas", "Lienz_RHC.SCN", "Lienz_RHCmini.tga",
    "Lienz_RHCThmb.tga", "Lienz_RHC_loading.jpg",
    /* GameData/Locations/Mills */
    "Mills.mas", "Millsmap.mas", "Mills_Long_rev.mas",
    /* GameData/Locations/Mills/Mills_Long */
    "MILLS_LONG.AIW", "MILLS_LONG.cam", "MILLS_LONG.gdb", "MILLS_LONG.SCN", "MILLS_LONGmini.tga",
    "MILLS_LONGThmb.tga", "MILLS_LONG_loading.jpg",
    /* GameData/Locations/Mills/Mills_Long_Rev */
    "Mills_Long_rev.AIW", "Mills_Long_rev.cam", "Mills_Long_rev.gdb", "Mills_Long_rev.SCN", "Mills_Long_revmini.tga",
    "Mills_Long_revThmb.tga", "Mills_Long_rev_loading.jpg",
    /* GameData/Locations/Mills/Mills_Short */
    "Mills_Short.AIW", "Mills_Short.cam", "Mills_Short.gdb", "Mills_Short.SCN", "Mills_Shortmini.tga",
    "Mills_ShortThmb.tga", "Mills_Short_loading.jpg",
    /* GameData/Locations/Montreal */
    "Montreal.mas", "Montreal.tdf", "Montreal_Maps.mas",
    /* GameData/Locations/Montreal/Montreal_GP */
    "MONTREAL_GP.AIW", "MONTREAL_GP.cam", "Montreal_GP.gdb", "MONTREAL_GP.SCN", "MONTREAL_GPmini.tga",
    "MONTREAL_GPThmb.tga", "MONTREAL_GP_loading.jpg",
    /* GameData/Locations/Northamptonshire */
    "Northamptonshire.mas", "Northamptonshire.tdf", "NorthamptonshireMaps.mas",
    /* GameData/Locations/Northamptonshire/NAS_BritishGP */
    "NasBGP.mas", "NAS_BritishGP.AIW", "NAS_BritishGP.cam", "NAS_BritishGP.gdb", "NAS_BritishGP.SCN",
    "NAS_BritishGPmini.tga", "NAS_BritishGPThmb.tga", "NAS_BritishGP_loading.jpg",
    /* GameData/Locations/Northamptonshire/NAS_International */
    "NasINTER.mas", "NAS_International.AIW", "NAS_International.cam", "NAS_International.gdb",
    "NAS_International.SCN", "NAS_Internationalmini.tga", "NAS_InternationalThmb.tga",
    "NAS_International_loading.jpg",
    /* GameData/Locations/Northamptonshire/NAS_National */
    "NasNAT.mas", "NAS_National.AIW", "NAS_National.cam", "NAS_National.gdb", "NAS_National.SCN",
    "NAS_Nationalmini.tga", "NAS_NationalThmb.tga", "NAS_National_loading.jpg",
    /* GameData/Locations/Nuerburg */
    "Nuerburg.mas", "Nuerburg.tdf", "NuerburgMaps.mas",
    /* GameData/Locations/Nuerburg/Nuer_EuropeanGP */
    "Nuer_EuropeanGP.AIW", "Nuer_EuropeanGP.cam", "Nuer_EuropeanGP.gdb", "Nuer_EuropeanGP.SCN",
    "Nuer_EuropeanGPmini.tga", "Nuer_EuropeanGPThmb.tga", "Nuer_EuropeanGP_loading.jpg",
    /* GameData/Locations/Nuerburg/Nuer_Sprint */
    "NuerSprint.mas", "Nuer_Sprint.AIW", "Nuer_Sprint.cam", "Nuer_Sprint.gdb", "Nuer_Sprint.SCN",
    "Nuer_Sprintmini.tga", "Nuer_SprintThmb.tga", "Nuer_Sprint_loading.jpg",
    /* GameData/Locations/OrchardLake */
    "ORCHARDLAKE.MAS", "ORCHARDLAKEMAP.MAS", "orchard_lake.tdf",
    /* GameData/Locations/OrchardLake/Orchard_Lake_Oval */
    "Orchard_Lake_Oval.AIW", "Orchard_Lake_Oval.cam", "Orchard_Lake_Oval.gdb", "Orchard_Lake_Oval.SCN",
    "ORCHARD_LAKE_OVALmini.tga", "ORCHARD_LAKE_OVALthmb.tga", "ORCHARD_LAKE_OVAL_LOADING.jpg",
    /* GameData/Locations/OrchardLake/Orchard_Lake_RC */
    "Orchard_Lake_RC.AIW", "Orchard_Lake_RC.cam", "Orchard_Lake_RC.gdb", "Orchard_Lake_RC.SCN",
    "ORCHARD_LAKE_RCmini.tga", "ORCHARD_LAKE_RCthmb.tga", "ORCHARD_LAKE_RC_LOADING.jpg",
    /* GameData/Locations/Sardian_Heights */
    "Sardian_Heights.mas", "Sardian_Heightsmap.mas",
    /* GameData/Locations/Sardian_Heights/S_Heights_Long */
    "S_HEIGHTS_LONG.AIW", "S_Heights_Long.cam", "S_Heights_Long.gdb", "S_HEIGHTS_LONG.SCN", "S_Heights_Longmini.tga",
    "S_Heights_LongThmb.tga", "S_Heights_Long_loading.jpg",
    /* GameData/Locations/Sardian_Heights/S_Heights_Short */
    "S_Heights_Short.AIW", "S_Heights_Short.cam", "S_Heights_Short.gdb", "S_Heights_Short.SCN",
    "S_Heights_Shortmini.tga", "S_Heights_ShortThmb.tga", "S_Heights_Short_loading.jpg",
    /* GameData/Locations/Toban */
    "Toban.mas", "Tobanmap.mas", "Toban_rev.mas",
    /* GameData/Locations/Toban/Toban_Long */
    "TOBAN_LONG.AIW", "TOBAN_LONG.cam", "TOBAN_LONG.gdb", "TOBAN_LONG.SCN", "TOBAN_LONGmini.tga",
    "TOBAN_LONGthmb.tga", "TOBAN_LONG_Loading.jpg",
    /* GameData/Locations/Toban/Toban_Long_24 */
    "Toban_Long_24.AIW", "Toban_Long_24.cam", "Toban_Long_24.gdb", "Toban_Long_24.SCN", "Toban_Long_24mini.tga",
    "Toban_Long_24thmb.tga", "Toban_Long_24_Loading.jpg",
    /* GameData/Locations/Toban/Toban_Long_Rev */
    "TOBAN_LONG_rev.AIW", "TOBAN_LONG_REV.cam", "TOBAN_LONG_REV.gdb", "TOBAN_LONG_rev.SCN", "TOBAN_LONG_REVmini.tga",
    "TOBAN_LONG_REVthmb.tga", "TOBAN_LONG_REV_Loading.jpg",
    /* GameData/Locations/Toban/Toban_Short */
    "TOBAN_Short.AIW", "TOBAN_Short.cam", "TOBAN_Short.gdb", "TOBAN_Short.SCN", "TOBAN_Shortmini.tga",
    "TOBAN_ShortThmb.tga", "TOBAN_Short_LOADING.jpg",
    /* GameData/Locations/Toban/Toban_Short_Rev */
    "TOBAN_Short_REV.AIW", "TOBAN_Short_REV.cam", "TOBAN_Short_REV.gdb", "TOBAN_Short_REV.SCN",
    "TOBAN_Short_REVmini.tga", "TOBAN_Short_REVThmb.tga", "TOBAN_Short_REV_LOADING.jpg",
    /* GameData/Talent */
    "AbdulCorrell.rcd", "AbdulJordan.rcd", "AbdulRoberts.rcd", "AbeVentra.rcd", "AdrianSmith.rcd", "AFieldstone.rcd",
    "AiWood.rcd", "AlanSmith.rcd", "AlanWood.rcd", "AlbertBlack.rcd", "AlexPeal.rcd", "AlvaroMendez.rcd",
    "AndyForsythe.rcd", "AnnaMink.rcd", "AnthonyParonaud.rcd", "AnthonyWilkin.rcd", "AriPopovich.rcd",
    "AuberlenHandKimberSmith.rcd", "BankyHolden.rcd", "BerettaSaelens.rcd", "BernardLagorce.rcd",
    "BernardTinseauO'Connell.rcd", "BiffBauer.rcd", "BiffElton.rcd", "BiffWaston.rcd", "BillMantooth.rcd",
    "BillRoquin.rcd", "BillZotta.rcd", "BLuddington.rcd", "BMatthews.rcd", "BobCypher.rcd", "BobFulton.rcd",
    "BortFamiglietti.rcd", "BortLang.rcd", "BOrton.rcd", "BouchutBlanchemainBerville.rcd",
    "BourdaisBlanchemainBerville.rcd", "BourdaisBrabhamMaxwell.rcd", "BrabhamWallaceDavies.rcd", "BradManning.rcd",
    "BradShuber.rcd", "BradWashington.rcd", "BradyStevens.rcd", "BrahbamMcCarthyBundy.rcd", "BrandonLang.rcd",
    "BrandonNixon.rcd", "BrandonSamson.rcd", "BrandonTimms.rcd", "BrentJamison.rcd", "BrittNixon.rcd",
    "BrittShah.rcd", "BrittWilson.rcd", "BruceJones.rcd", "BrunoLee.rcd", "BuddyLittle.rcd", "BundyBernardPurner.rcd",
    "BusterDevall.rcd", "BusterHolden.rcd", "BusterTimms.rcd", "CathyPane.rcd", "ChanceRobert.rcd",
    "CharlesSellers.rcd", "ChrisFulton.rcd", "ChrisLang.rcd", "ChristianAlamana.rcd", "ChuckLing.rcd", "CJames.rcd",
    "ClarkBlack.rcd", "ClarkJefferson.rcd", "ClarkNosse.rcd", "ClarkWashington.rcd", "ClaudeCypher.rcd",
    "ClaudeElton.rcd", "CliffTimms.rcd", "ClintBenton.rcd", "ClintCypher.rcd", "CMcCowen.rcd", "CorbinEvans.rcd",
    "CoryDaily.rcd", "CPhillips.rcd", "CurtisLee.rcd", "CurtisMasters.rcd", "CurtisSullivan.rcd", "CWilliams.rcd",
    "DaleWashington.rcd", "DanPanoz.rcd", "DanPeal.rcd", "DarinAbner.rcd", "DarinBlack.rcd", "DarinCage.rcd",
    "DarinWinkler.rcd", "DarrenCarlson.rcd", "DaveEscort.rcd", "DavidHentz.rcd", "DavidSchlurz.rcd", "DeanSerkes.rcd",
    "DennisWilson.rcd", "Dialog.ini", "DickJordan.rcd", "DickRoquin.rcd", "DrakeFinster.rcd", "DrakeSpencer.rcd",
    "DrakeWilliams.rcd", "DustinElders.rcd", "ErnieMantooth.rcd", "ErniePhilips.rcd", "EvanCage.rcd",
    "FernandoOrtez.rcd", "FranckDumas.rcd", "FrankTimms.rcd", "FredCorleone.rcd", "FredKesler.rcd", "FredLewis.rcd",
    "FredLincoln.rcd", "GaryBauer.rcd", "GaryDaly.rcd", "GaryReid.rcd", "GaryWilson.rcd", "GeoffreyLewis.rcd",
    "GeorgeMilnius.rcd", "GjonCamaj.rcd", "GusFowler.rcd", "GusGrant.rcd", "GusHarvey.rcd", "GusNixon.rcd",
    "HankCorrell.rcd", "HankDevall.rcd", "HankJordan.rcd", "HankLincoln.rcd", "HankWashington.rcd", "HansOrtelli.rcd",
    "HaroldStump.rcd", "HenryMerriman.rcd", "HidekeOsaka.rcd", "HLiefer.rcd", "HughesBell.rcd", "IDudley.rcd",
    "IvanCrump.rcd", "JackBower.rcd", "JacksonHills.rcd", "JacobPierson.rcd", "JamesFritz.rcd", "JamesSmith.rcd",
    "JAndrews.rcd", "JanFrichter.rcd", "JBlack.rcd", "JDurden.rcd", "JeffFreezewell.rcd", "JeremyBaker.rcd",
    "JeremyMiller.rcd", "JeremyYokum.rcd", "JerryLomonaco.rcd", "JimJackson.rcd", "JimMiller.rcd", "JimmyPultz.rcd",
    "JoeCampana.rcd", "JoeGibson.rcd", "JoelGrewett.rcd", "JoeMartinez.rcd", "JoeMiller.rcd", "JohanRagnarsson.rcd",
    "JohnLeverett.rcd", "JohnLucas.rcd", "JohnnySpencer.rcd", "JohnPeal.rcd", "JohnRadon.rcd", "JohnTomlinson.rcd",
    "JohnWright.rcd", "JuanPabloMendez.rcd", "JuanPerez.rcd", "JudeRosso.rcd", "JunqueiraJeannetteMilner.rcd",
    "Keikki Nokolain.rcd", "KennyJones.rcd", "KenWashington.rcd", "KenWilson.rcd", "KevinKosiorek.rcd",
    "Kimber-SmithHines.rcd", "KimberSmithWatts.rcd", "KJohnson.rcd", "KlauseGoble.rcd", "KlauseManning.rcd",
    "KurtPierson.rcd", "KyleTerting.rcd", "LAbrahms.rcd", "LagorceBernardBouillon.rcd", "LarryBauer.rcd",
    "LarryFowler.rcd", "LarryPatterson.rcd", "LarryShaver.rcd", "LarryUlysses.rcd", "LasserreDean.rcd",
    "LaurentEvenisse.rcd", "LCorleone.rcd", "LesterEvans.rcd", "LesterJordan.rcd", "LesterSober.rcd",
    "LizDellarocco.rcd", "MathewCrowley.rcd", "MattBeck.rcd", "MaxwellSellers.rcd", "MDaly.rcd", "MDiPonio.rcd",
    "MFaction.rcd", "Michael Darrell.rcd", "MichaelBorda.rcd", "MichaelPiola.rcd", "MichaelSchmidt.rcd",
    "MikeMook.rcd", "MikeZielinski.rcd", "MingLi.rcd", "NickPeterson.rcd", "NielsenBundyTinseau.rcd",
    "NikiKovalev.rcd", "NortonScraples.rcd", "OsloGrouper.rcd", "OsloRogers.rcd", "ParkerPennington.rcd",
    "PatrickThompson.rcd", "PaulGrouper.rcd", "PaulRiley.rcd", "PaulSmith.rcd", "PaulZimmerman.rcd",
    "PeterTomkid.rcd", "PeterWong.rcd", "PLang.rcd", "RalfCorrell.rcd", "RalfGreen.rcd", "RandallOsbourne.rcd",
    "RandyDaniels.rcd", "RandyVeder.rcd", "RDonaldson.rcd", "ReaganDonaldson.rcd", "RickyClawson.rcd",
    "RickyJefferson.rcd", "RobBenton.rcd", "RobertCrypto.rcd", "RobertHanker.rcd", "RobertWright.rcd",
    "RobKesler.rcd", "RogerBrady.rcd", "RonaldHarvey.rcd", "RonaldLang.rcd", "RonaldLee.rcd", "RonaldTariaki.rcd",
    "RonaldWilson.rcd", "RoyHines.rcd", "RoyMandrake.rcd", "RoyShork.rcd", "RoyWinger.rcd", "RoyZotta.rcd",
    "RuddyFaction.rcd", "RuddyFuller.rcd", "RudolphBenton.rcd", "SalDaniels.rcd", "SalMatthews.rcd", "SalPhilips.rcd",
    "SamElkins.rcd", "SandyFowler.rcd", "SandyGrouper.rcd", "SeanPivek.rcd", "SidBradfield.rcd", "SteveBauer.rcd",
    "SteveBenton.rcd", "SteveFodale.rcd", "TerenceGroening.rcd", "TerryMatthews.rcd", "TerryUnderwood.rcd",
    "ThadNosse.rcd", "ThorBenton.rcd", "TimPatterson.rcd", "TimTzou.rcd", "TimZotta.rcd", "TomlinsonDean.rcd",
    "TomlinsonKimberSmithDean.rcd", "TomMilner.rcd", "TonyCorrell.rcd", "TonyRoberts.rcd", "TonySamson.rcd",
    "Tora Naga.rcd", "ValentinoFittipaldi.rcd", "VelayBoullionKaufmann.rcd", "VickGreen.rcd", "VickRoquin.rcd",
    "VinceEvans.rcd", "VinceMiller.rcd", "VladimirGorsky.rcd", "WallaceWeaverLeitzinger.rcd", "WalterCrankshaw.rcd",
    "WalterFamiglietti.rcd", "WandaParingua.rcd", "WayneElton.rcd", "WayneEvans.rcd", "WendyLukis.rcd",
    "WesleyBauer.rcd", "WesleyLee.rcd", "ZacheryFaust.rcd", "ZacheryNosse.rcd", "ZanderAlbright.rcd",
    "ZebuDapony.rcd",
    /* GameData/Vehicles */
    "cmaps.mas", "damage.ini", "default.cam", "default.sfx", "doublewishbone.pm", "HeadPhysics.ini", "Multicar.mas",
    "MultiplayerVehicle.SCN", "rFHUD.mas", "showroom.mas", "Vview.scn",
    /* GameData/Vehicles/FBMW07 */
    "2007_F1_Bridgestone_Tires.tbc", "BMW.gen", "BMW2007.MAS", "BMWP86-7_engine.ini", "BMW_cockpitinfo.ini",
    "BMW_damage.ini", "BMW_F1.07.hdv", "BMW_F1.07_susp.pm", "BMW_F1.07_Upgrades.ini", "BMW_Gears.ini",
    "BMW_Spinner.gen", "F107_cams.cam", "FormulaIS.sfx", "HeadPhysics.ini", "TrackConfigsBase.ini",
    /* GameData/Vehicles/FBMW07/SAUBER */
    "BMW.dds", "BMWDRIVER.dds", "BMWEXTRA0.dds", "BMWEXTRA1.dds", "BMWEXTRA2.dds", "BMWEXTRA3.dds", "BMWWING.dds",
    "NH07.veh", "RK07.veh",
    /* GameData/Vehicles/FormulaIS/Season_2006 */
    "Form06.gen", "Form06.hdv", "Form06.MAS", "Form06_cockpitinfo.ini", "Form06_Damage.ini", "Form06_Engine.ini",
    "Form06_Gears.ini", "Form06_Spinner.gen", "Form06_Susp.pm", "Form06_Tires.tbc", "Form06_Upgrades.ini",
    "FormulaIS06.sfx", "FormulaIS06_cams.cam", "HeadPhysics.ini", "Orchard Lake Oval.svm", "Toban Long.svm",
    "TrackConfigsBase.ini",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/BALLRACING */
    "form06_01.veh", "form06_02.veh", "form_01.dds", "form_01.txt", "form_01driver.dds", "form_01helmet.dds",
    "form_01number.tga", "form_01team.tga", "form_02.dds", "form_02.txt", "form_02driver.dds", "form_02helmet.dds",
    "form_02number.tga", "form_02team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/DUISBURG */
    "form06_05.veh", "form06_06.veh", "form_05.dds", "form_05.txt", "form_05driver.dds", "form_05helmet.dds",
    "form_05number.tga", "form_05team.tga", "form_06.dds", "form_06.txt", "form_06driver.dds", "form_06helmet.dds",
    "form_06number.tga", "form_06team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/Green Panther */
    "form06_15.veh", "form06_16.veh", "form_15.dds", "form_15.txt", "form_15driver.dds", "form_15helmet.dds",
    "form_15number.tga", "form_15team.tga", "form_16.dds", "form_16.txt", "form_16driver.dds", "form_16helmet.dds",
    "form_16number.tga", "form_16team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/GROENING */
    "form06_09.veh", "form06_10.veh", "form_09.dds", "form_09.txt", "form_09driver.dds", "form_09helmet.dds",
    "form_09number.tga", "form_09team.tga", "form_10.dds", "form_10.txt", "form_10driver.dds", "form_10helmet.dds",
    "form_10number.tga", "form_10team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/LUCASPRO */
    "form06_19.veh", "form06_20.veh", "form_19.dds", "form_19.txt", "form_19driver.dds", "form_19helmet.dds",
    "form_19number.tga", "form_19team.tga", "form_20.dds", "form_20.txt", "form_20driver.dds", "form_20helmet.dds",
    "form_20number.tga", "form_20team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/MILLER */
    "form06_11.veh", "form06_12.veh", "form_11.dds", "form_11.txt", "form_11driver.dds", "form_11helmet.dds",
    "form_11number.tga", "form_11team.tga", "form_12.dds", "form_12.txt", "form_12driver.dds", "form_12helmet.dds",
    "form_12number.tga", "form_12team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/PEALLE */
    "form06_17.veh", "form06_18.veh", "form_17.dds", "form_17.txt", "form_17driver.dds", "form_17helmet.dds",
    "form_17number.tga", "form_17team.tga", "form_18.dds", "form_18.txt", "form_18driver.dds", "form_18helmet.dds",
    "form_18number.tga", "form_18team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/RFACTOR */
    "form06_07.veh", "form06_08.veh", "form_07.dds", "form_07.txt", "form_07driver.dds", "form_07helmet.dds",
    "form_07number.tga", "form_07team.tga", "form_08.dds", "form_08.txt", "form_08driver.dds", "form_08helmet.dds",
    "form_08number.tga", "form_08team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/SILVERWINGS */
    "form06_03.veh", "form06_04.veh", "form_03.dds", "form_03.txt", "form_03driver.dds", "form_03helmet.dds",
    "form_03number.tga", "form_03team.tga", "form_04.dds", "form_04.txt", "form_04driver.dds", "form_04helmet.dds",
    "form_04number.tga", "form_04team.tga",
    /* GameData/Vehicles/FormulaIS/Season_2006/All_Teams/Z */
    "form06_13.veh", "form06_14.veh", "form_13.dds", "form_13.txt", "form_13driver.dds", "form_13helmet.dds",
    "form_13number.tga", "form_13team.tga", "form_14.dds", "form_14.txt", "form_14driver.dds", "form_14helmet.dds",
    "form_14number.tga", "form_14team.tga",
    /* GameData/Vehicles/Hammer */
    "Hammer.hdv", "Hammer.mas", "Hammer.pm", "Hammer.sfx", "Hammer_cams.cam", "Hammer_cockpitinfo.ini",
    "Hammer_engine.ini", "Hammer_Gears.ini", "Hammer_spinner.gen", "Hammer_Tires_lvl1.tbc", "Hammer_Tires_lvl2.tbc",
    "Hammer_Tires_lvl3.tbc", "Hammer_upgrades.gen", "Hammer_Upgrades.ini",
    /* GameData/Vehicles/Hammer/Hammer6/Dapony_Auto_Parts */
    "Dapony Auto Partsicon.tga", "Dapony_Auto_18.dds", "Dapony_Auto_18.txt", "Dapony_Auto_18.veh",
    "Dapony_Auto_18drvr.tga", "Dapony_Auto_18number.tga", "Dapony_Auto_18rims.dds",
    /* GameData/Vehicles/Hammer/Hammer6/Detroit_Racing */
    "Detroit Racingicon.tga", "Detroit_Racing_16.dds", "Detroit_Racing_16.txt", "Detroit_Racing_16.veh",
    "Detroit_Racing_16drvr.tga", "Detroit_Racing_16number.tga", "Detroit_Racing_17.dds", "Detroit_Racing_17.txt",
    "Detroit_Racing_17.veh", "Detroit_Racing_17drvr.tga", "Detroit_Racing_17number.tga",
    /* GameData/Vehicles/Hammer/Hammer6/Viperpainter */
    "Viperpainter Racingicon.tga", "Viperpainter_3.dds", "Viperpainter_3.txt", "Viperpainter_3.veh",
    "Viperpainter_3drvr.tga", "Viperpainter_3number.tga", "Viperpainter_8.dds", "Viperpainter_8.txt",
    "Viperpainter_8.veh", "Viperpainter_8drvr.tga", "Viperpainter_8number.tga",
    /* GameData/Vehicles/Hammer/HammerCompR/Black_Ice */
    "Black Ice Racingicon.tga", "Black_Ice_44.dds", "Black_Ice_44.veh", "Black_Ice_44drvr.tga",
    "Black_Ice_44number.tga", "Black_Ice_44rims.dds",
    /* GameData/Vehicles/Hammer/HammerCompR/Vault */
    "Vault of Midnighticon.tga", "Voh_54.dds", "VoH_54.veh", "VoH_54drvr.tga", "VoH_54number.tga", "Voh_54rims.dds",
    "Voh_55.dds", "VoH_55.veh", "VoH_55drvr.tga", "VoH_55number.tga", "Voh_55rims.dds",
    /* GameData/Vehicles/Hammer/HammerCompR/West_Texas */
    "West Texas Motorsportsicon.tga", "west_texas_77.dds", "west_texas_77.veh", "west_texas_77drvr.tga",
    "west_texas_77number.tga", "west_texas_77rims.dds", "west_texas_78.dds", "west_texas_78.veh",
    "west_texas_78drvr.tga", "west_texas_78number.tga", "west_texas_78rims.dds",
    /* GameData/Vehicles/Hammer/HammerGT/Banky_Racing */
    "Banky Motorsportsicon.tga", "Banky_31.dds", "Banky_31.veh", "Banky_31drvr.tga", "Banky_31number.tga",
    /* GameData/Vehicles/Hammer/HammerGT/Red_Square */
    "Red Square Racingicon.tga", "Red_Square_41.dds", "Red_Square_41.veh", "Red_Square_41drvr.tga",
    "Red_Square_41number.tga", "Red_Square_41rims.dds", "Red_Square_42.dds", "Red_Square_42.veh",
    "Red_Square_42drvr.tga", "Red_Square_42number.tga", "Red_Square_42rims.dds",
    /* GameData/Vehicles/Hammer/HammerGT/Team_Spanner */
    "Spanner_61.dds", "Spanner_61.veh", "Spanner_61drvr.tga", "Spanner_61number.tga", "Spanner_62.dds",
    "Spanner_62.veh", "Spanner_62drvr.tga", "Spanner_62number.tga", "Team Spannericon.tga",
    /* GameData/Vehicles/Hammer/SRGP */
    "SRGPlogo.tga",
    /* GameData/Vehicles/Hammer/SRGP/Campana */
    "Campana_H27.dds", "Campana_H27.txt", "Campana_H27.veh", "Campana_H27number.tga", "Campana_H27team.tga",
    /* GameData/Vehicles/Hammer/SRGP/DRD */
    "DRD_H25.dds", "DRD_H25.txt", "DRD_H25.veh", "DRD_H25number.tga", "DRD_H25team.tga",
    /* GameData/Vehicles/Hammer/SRGP/ImageSpace_Racing */
    "rfactor_20.dds", "rfactor_20.txt", "rfactor_20.veh", "rfactor_20number.tga", "rfactor_20rims.dds",
    "rfactor_20team.tga",
    /* GameData/Vehicles/Hammer/SRGP/Ronin_Works */
    "Ronin_Works_84.dds", "Ronin_Works_84.txt", "Ronin_Works_84.veh", "Ronin_Works_84number.tga",
    "Ronin_Works_84rims.dds", "Ronin_Works_84team.tga", "Ronin_Works_85.dds", "Ronin_Works_85.txt",
    "Ronin_Works_85.veh", "Ronin_Works_85number.tga", "Ronin_Works_85rims.dds", "Ronin_Works_85team.tga",
    /* GameData/Vehicles/Hammer/SRGP/Shub */
    "Shub_H29.dds", "Shub_H29.txt", "Shub_H29.veh", "Shub_H29number.tga", "Shub_H29team.tga",
    /* GameData/Vehicles/Hammer/SRGP/Skend */
    "Skend_H30.dds", "Skend_H30.txt", "Skend_H30.veh", "Skend_H30number.tga", "Skend_H30team.tga",
    /* GameData/Vehicles/Hammer/SRGP/Tbone */
    "Tbone_H04.dds", "Tbone_H04.txt", "Tbone_H04.veh", "Tbone_H04number.tga", "Tbone_H04rims.dds",
    "Tbone_H04team.tga",
    /* GameData/Vehicles/Howston */
    "H6.MAS", "Howston.sfx", "Howston_cams.cam", "HW.hdv", "HW_cockpitinfo.ini", "HW_engine.ini", "HW_Gears.ini",
    "HW_Spinner.gen", "HW_Susp.pm", "HW_Tires_lvl1.tbc", "HW_Tires_lvl2.tbc", "HW_Tires_lvl3.tbc", "HW_upgrades.gen",
    "HW_Upgrades.ini",
    /* GameData/Vehicles/Howston/GP1/JS Supply */
    "JSSUP_19.dds", "JSSUP_19.txt", "JSSUP_19.veh", "JSSUP_19Helmet.dds", "JSSUP_20.dds", "JSSUP_20.txt",
    "JSSUP_20.veh", "JSSUP_20Helmet.dds",
    /* GameData/Vehicles/Howston/GP1/TCI */
    "TCI_17.dds", "TCI_17.txt", "TCI_17.veh", "TCI_18.dds", "TCI_18.txt", "TCI_18.veh",
    /* GameData/Vehicles/Howston/GP1/Xtreme DDF */
    "XDDF_21.dds", "XDDF_21.txt", "XDDF_21.veh", "XDDF_22.dds", "XDDF_22.txt", "XDDF_22.veh",
    /* GameData/Vehicles/Howston/GP2/Eastern */
    "Eastern_13.dds", "Eastern_13.txt", "Eastern_13.veh", "Eastern_14.dds", "Eastern_14.txt", "Eastern_14.veh",
    /* GameData/Vehicles/Howston/GP2/Global */
    "Global_11.dds", "Global_11.txt", "Global_11.veh", "Global_12.dds", "Global_12.txt", "Global_12.veh",
    /* GameData/Vehicles/Howston/GP2/OutDoor */
    "Outdoor_15.dds", "Outdoor_15.txt", "Outdoor_15.veh", "Outdoor_16.dds", "Outdoor_16.txt", "Outdoor_16.veh",
    /* GameData/Vehicles/Howston/GP3/Team Green */
    "Green_05.dds", "Green_05.txt", "Green_05.veh",
    /* GameData/Vehicles/Howston/GP3/Team White */
    "White_07.dds", "White_07.txt", "White_07.veh", "White_08.dds", "White_08.txt", "White_08.veh",
    /* GameData/Vehicles/Howston/GP3/Team Yellow */
    "Yellow_09.dds", "Yellow_09.txt", "Yellow_09.veh",
    /* GameData/Vehicles/Howston/SRGP */
    "SRGPlogo.tga",
    /* GameData/Vehicles/Howston/SRGP/Campana */
    "Campana_27.dds", "Campana_27.veh",
    /* GameData/Vehicles/Howston/SRGP/DRD */
    "Diponio_25.dds", "Diponio_25.txt", "Diponio_25.veh",
    /* GameData/Vehicles/Howston/SRGP/SAI */
    "SAI_38.dds", "SAI_38.txt", "SAI_38.veh",
    /* GameData/Vehicles/Howston/SRGP/Shub */
    "Shuber_29.dds", "Shuber_29.veh",
    /* GameData/Vehicles/Howston/SRGP/Skend */
    "Ske_30.dds", "Ske_30.veh", "Ske_30window.dds",
    /* GameData/Vehicles/Howston/SRGP/Tbone */
    "Tbo_04.dds", "Tbo_04.veh",
    /* GameData/Vehicles/Howston/SRGP/Team Blue */
    "Ble_01.dds", "ble_01.veh",
    /* GameData/Vehicles/Howston/SRGP/Team Red */
    "Red_03.dds", "Red_03.veh",
    /* GameData/Vehicles/Howston/SRGP/Team Silver */
    "Sil_40.dds", "sil_40.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006 */
    "NSC06.MAS", "NSC06_cams.cam", "NSC06_Centennial.hdv", "NSC06_Centennial.sfx", "NSC06_cockpitinfo.ini",
    "NSC06_Damage.ini", "NSC06_Edgar.hdv", "NSC06_Edgar.sfx", "NSC06_engine.ini", "NSC06_Gears.ini",
    "NSC06_HeadPhysics.ini", "NSC06_platetires.tbc", "NSC06_restricted_engine.ini", "NSC06_roadtires.tbc",
    "NSC06_shorttires.tbc", "NSC06_Spinner.gen", "NSC06_susp.pm", "NSC06_tires.tbc", "NSC06_Titan.hdv",
    "NSC06_Titan.sfx", "NSC06_Upgrades.gen", "NSC06_Upgrades.ini", "TrackConfigsBase.ini",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial */
    "Centenniallogo.tga",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_01 */
    "NSC06_01.dds", "NSC06_01.txt", "NSC06_01.veh", "NSC06_01pitbox.dds",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_1 */
    "NSC06_1.dds", "NSC06_1.txt", "NSC06_1.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_11 */
    "NSC06_11.dds", "NSC06_11.txt", "NSC06_11.veh", "NSC06_11pitbox.dds",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_14 */
    "NSC06_14.dds", "NSC06_14.txt", "NSC06_14.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_15 */
    "NSC06_15.dds", "NSC06_15.txt", "NSC06_15.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_18 */
    "NSC06_18.dds", "NSC06_18.txt", "NSC06_18.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_20 */
    "NSC06_20.dds", "NSC06_20.txt", "NSC06_20.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_24 */
    "NSC06_24.dds", "NSC06_24.txt", "NSC06_24.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_25 */
    "NSC06_25.dds", "NSC06_25.txt", "NSC06_25.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_27 */
    "NSC06_27.dds", "NSC06_27.txt", "NSC06_27.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_29 */
    "NSC06_29.dds", "NSC06_29.txt", "NSC06_29.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_36 */
    "NSC06_36.dds", "NSC06_36.txt", "NSC06_36.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_4 */
    "NSC06_4.dds", "NSC06_4.txt", "NSC06_4.veh", "NSC06_4pitbox.dds",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_48 */
    "NSC06_48.dds", "NSC06_48.txt", "NSC06_48.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_8 */
    "NSC06_8.dds", "NSC06_8.txt", "NSC06_8.veh", "NSC06_8pitbox.dds",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar */
    "Edgarlogo.tga",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_0 */
    "NSC06_0.dds", "NSC06_0.txt", "NSC06_0.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_16 */
    "NSC06_16.dds", "NSC06_16.txt", "NSC06_16.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_17 */
    "NSC06_17.dds", "NSC06_17.txt", "NSC06_17.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_21 */
    "NSC06_21.dds", "NSC06_21.txt", "NSC06_21.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_23 */
    "NSC06_23.dds", "NSC06_23.txt", "NSC06_23.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_26 */
    "NSC06_26.dds", "NSC06_26.txt", "NSC06_26.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_32 */
    "NSC06_32.dds", "NSC06_32.txt", "NSC06_32.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_6 */
    "NSC06_6.dds", "NSC06_6.txt", "NSC06_6.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_99 */
    "NSC06_99.dds", "NSC06_99.txt", "NSC06_99.veh", "NSC06_99pitbox.dds",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan */
    "Titanlogo.tga",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_10 */
    "NSC06_10.dds", "NSC06_10.txt", "NSC06_10.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_12 */
    "NSC06_12.dds", "NSC06_12.txt", "NSC06_12.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_19 */
    "NSC06_19.dds", "NSC06_19.txt", "NSC06_19.veh", "NSC06_19pitbox.dds",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_2 */
    "NSC06_2.dds", "NSC06_2.txt", "NSC06_2.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_22 */
    "NSC06_22.dds", "NSC06_22.txt", "NSC06_22.veh", "NSC06_22pitbox.dds",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_40 */
    "NSC06_40.dds", "NSC06_40.txt", "NSC06_40.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_41 */
    "NSC06_41.dds", "NSC06_41.txt", "NSC06_41.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_43 */
    "NSC06_43.dds", "NSC06_43.txt", "NSC06_43.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_45 */
    "NSC06_45.dds", "NSC06_45.txt", "NSC06_45.veh",
    /* GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_9 */
    "NSC06_9.dds", "NSC06_9.txt", "NSC06_9.veh",
    /* GameData/Vehicles/PaceCar/Hammer_PC */
    "Hammer_PC.gen", "Hammer_PC.hdv", "Hammer_PC.mas", "Hammer_PC.pm", "Hammer_PC.veh", "Hammer_PC_engine.ini",
    "hammer_PC_gears.ini", "hammer_PC_tires_lvl1.tbc",
    /* GameData/Vehicles/PaceCar/Panoz_PC */
    "default.sfx", "Panoz_PC.cam", "Panoz_PC.gen", "Panoz_PC.hdv", "Panoz_PC.ini", "Panoz_PC.mas", "Panoz_PC.pm",
    "Panoz_PC.tbc", "Panoz_PC.veh", "Panoz_PC_Damage.ini", "Panoz_PC_Gears.ini", "Panoz_PC_Skin.dds",
    /* GameData/Vehicles/Panoz */
    "1997_GT1_Goodyear_Tires.tbc", "1997_GT1_Michelin_Tires.tbc", "1998_GT1_Michelin_Tires.tbc",
    "2003_GT1_Michelin_Tires.tbc", "2004_GT1_Michelin_Tires.tbc", "2006_GT2_Pirelli_Tires.tbc",
    "2007_GT2_Pirelli_Tires.tbc", "2007_GT2_Yokohama_Tires.tbc", "ALMS.sfx", "ALMS2007P_Spinner.gen",
    "ALMS2007P_upgrades.gen", "ALMS2007_LIGHTS.mas", "ALMS2007_Spinner.gen", "ALMS2007_upgrades.gen", "ALMS_cams.cam",
    "ALMS_cockpitinfo.ini", "ALMS_LIGHTS.mas", "ALMS_Spinner.gen", "ALMS_upgrades.gen", "ALMS_Upgrades.ini",
    "Esp.sfx", "EspCabriolet_GTLMSpinner.gen", "EspCabriolet_GTLMUpgrades.gen", "EspCabriolet_JRDSpinner.gen",
    "EspCabriolet_JRDUpgrades.gen", "EspCabriolet_Spinner.gen", "EspCabriolet_Upgrades.gen",
    "EspCabriolet_Upgrades.ini", "EspCoupe_GTLMSpinner.gen", "EspCoupe_GTLMUpgrades.gen", "EspCoupe_JRDSpinner.gen",
    "EspCoupe_JRDUpgrades.gen", "EspCoupe_Spinner.gen", "EspCoupe_Upgrades.gen", "EspCoupe_Upgrades.ini",
    "Esperante.hdv", "EsperanteALMS2006.hdv", "EsperanteALMS2007_Pirelli.hdv", "EsperanteALMS2007_Yokohama.hdv",
    "EsperanteGT.hdv", "EsperanteGTLM.hdv", "EsperanteGTR1.hdv", "EsperanteGTR1Hybrid_1998_Michelin.hdv",
    "EsperanteGTR1_1997_GoodYear.hdv", "EsperanteGTR1_1997_Michelin.hdv", "EsperanteGTR1_1998_Michelin.hdv",
    "EsperanteGTR1_2003_Michelin.hdv", "EsperanteGTR1_2004_Michelin.hdv", "EsperanteGTS.hdv", "EsperanteJRD.hdv",
    "EspGTCabriolet_Upgrades.ini", "EspGTCoupe_Upgrades.ini", "EspGTLM.sfx", "EspGTLMCabriolet_Upgrades.ini",
    "EspGTLMCoupe_Upgrades.ini", "EspJRDCabriolet_Upgrades.ini", "EspJRDCoupe_Upgrades.ini", "Esp_ALMS_Susp.pm",
    "Esp_cams.cam", "Esp_cockpitinfo.ini", "Esp_GTR1_Susp.pm", "Esp_JRDcockpitinfo.ini", "ESP_LIGHTS.mas",
    "Esp_Susp.pm", "Esp_Tires_GTS.tbc", "Esp_Tires_GTS2.tbc", "Esp_Tires_lvl1.tbc", "Esp_Tires_lvl2.tbc",
    "Esp_Tires_lvl3.tbc", "Esp_Tires_lvl4.tbc", "Esp_Tires_lvl5.tbc", "FordGTS_engine.ini",
    "FordV8Supercharged_engine.ini", "FordV8_engine.ini", "GTLMALMS_engine.ini", "GTR1.sfx", "GTR12004_Spinner.gen",
    "GTR12004_upgrades.gen", "GTR1B_Spinner.gen", "GTR1B_upgrades.gen", "GTR1C_Spinner.gen", "GTR1C_upgrades.gen",
    "GTR1hybrid.sfx", "GTR1Hybrid_Upgrades_1998.ini", "GTR1H_Spinner.gen", "GTR1H_upgrades.gen", "GTR1_cams.cam",
    "GTR1_cockpitinfo.ini", "GTR1_LIGHTS.mas", "GTR1_Spinner.gen", "GTR1_Tires.tbc", "GTR1_upgrades.gen",
    "GTR1_Upgrades.ini", "GTR1_Upgrades_1997.ini", "GTR1_Upgrades_1998.ini", "GTR1_Upgrades_2003.ini",
    "GTR1_Upgrades_2004.ini", "GTS.sfx", "GTS_cams.cam", "GTS_cockpitinfo.ini", "GTS_LIGHTS.mas", "GTS_Spinner.gen",
    "GTS_Susp.pm", "GTS_upgrades.gen", "GTS_Upgrades.ini", "Hewland_IGT-C_Gears.ini",
    "JRDFordV8Supercharged_engine.ini", "PanozGT2_Damage.ini", "PanozGTR1Hybrid_1998_Engine.ini",
    "PanozGTR1_1997_Engine.ini", "PanozGTR1_1998_Engine.ini", "PanozGTR1_2003_Engine.ini", "PanozGTR1_Damage.ini",
    "PanozGTR1_Engine.ini", "PanozGTS_Damage.ini", "PanozRoadCar_Damage.ini", "panoz_alms.mas", "panoz_common.mas",
    "panoz_esperante.mas", "panoz_gtr1.mas", "panoz_gtr1_hybrid.mas", "panoz_gts.mas", "TremecT56_Gears.ini",
    "TremecTKO-600_Gears.ini", "TremecTR3650_Gears.ini", "X-Trac_Panoz_Gears.ini",
    /* GameData/Vehicles/Panoz/Esp */
    "Esp_CabrioGrey.veh", "Esp_CabrioRed.veh", "Esp_CoupeGrey.veh", "Esp_CoupeRed.veh", "Esp_Grey.dds",
    "Esp_GreyHelmet.dds", "Esp_Red.dds", "Esp_RedHelmet.dds",
    /* GameData/Vehicles/Panoz/EspALMS/AmericanMotors */
    "ALMS_15.dds", "ALMS_15.veh", "ALMS_15extra0.dds", "ALMS_16.dds", "ALMS_16.veh", "ALMS_16extra0.dds",
    /* GameData/Vehicles/Panoz/EspALMS/FPerformance */
    "ALMS_10.dds", "ALMS_10.veh", "ALMS_10extra0.dds", "ALMS_11.dds", "ALMS_11.veh", "ALMS_11extra0.dds",
    /* GameData/Vehicles/Panoz/EspALMS/GRD Racing */
    "ALMS_32.dds", "ALMS_32.veh", "ALMS_32extra0.dds", "ALMS_33.dds", "ALMS_33.veh", "ALMS_33extra0.dds",
    /* GameData/Vehicles/Panoz/EspALMS/LightspeedRacing */
    "ALMS_27.dds", "ALMS_27.veh", "ALMS_27extra0.dds", "ALMS_28.dds", "ALMS_28.veh", "ALMS_28extra0.dds",
    /* GameData/Vehicles/Panoz/EspALMS/MULTIMATIC */
    "ALMS_50.dds", "ALMS_50.txt", "ALMS_50.veh", "ALMS_50extra0.dds", "ALMS_50extra3.dds", "ALMS_50helmet.dds",
    "ALMS_51.dds", "ALMS_51.veh", "ALMS_51extra0.dds", "ALMS_51extra3.dds", "ALMS_51helmet.dds",
    /* GameData/Vehicles/Panoz/EspALMS/PaulSmithRacing */
    "ALMS_88.dds", "ALMS_88.veh", "ALMS_88extra0.dds", "ALMS_89.dds", "ALMS_89.veh", "ALMS_89extra0.dds",
    /* GameData/Vehicles/Panoz/EspALMS/Pierson */
    "ALMS_41.dds", "ALMS_41.veh", "ALMS_41extra0.dds", "ALMS_42.dds", "ALMS_42.veh", "ALMS_42extra0.dds",
    /* GameData/Vehicles/Panoz/EspALMS/PTG */
    "ALMS_21.dds", "ALMS_21.veh", "ALMS_21extra0.dds", "ALMS_22.dds", "ALMS_22.veh", "ALMS_22extra0.dds",
    /* GameData/Vehicles/Panoz/EspALMS/TeamLNT */
    "ALMS_81.dds", "ALMS_81.veh", "ALMS_81extra0.dds", "ALMS_81_2007.veh", "ALMS_82.dds", "ALMS_82.veh",
    "ALMS_82_2007.veh", "BGTC_50.dds", "BGTC_50.veh", "BGTC_51.dds", "BGTC_51.veh", "BGTC_57.dds", "BGTC_57.veh",
    /* GameData/Vehicles/Panoz/EspGT */
    "EspGT_CabrioGrey.veh", "EspGT_CabrioRed.veh", "EspGT_CoupeGrey.veh", "EspGT_CoupeRed.veh", "Esp_grey.dds",
    "Esp_greyHelmet.dds", "Esp_red.dds", "Esp_redHelmet.dds",
    /* GameData/Vehicles/Panoz/EspGTLM */
    "EspGTLM_CabrioGrey.veh", "EspGTLM_CabrioShiny.veh", "EspGTLM_CoupeGrey.veh", "EspGTLM_CoupeShiny.veh",
    "EspGTLM_grey.dds", "EspGTLM_greyHelmet.dds", "EspGTLM_Shiny.dds", "EspGTLM_ShinyHelmet.dds",
    /* GameData/Vehicles/Panoz/EspGTR1/DAMS */
    "GTP_10.veh", "GTR1_10.dds", "GTR1_10window.dds", "GTR1_20.dds", "GTR1_20.veh", "GTR1_20window.dds",
    "GTR1_22window.dds", "GTR1_52.dds", "GTR1_52.veh", "GTR1_52helmet.dds", "GTR1_52window.dds", "GTR1_53.dds",
    "GTR1_53.veh",
    /* GameData/Vehicles/Panoz/EspGTR1/David Price Racing */
    "GTR1_4.dds", "GTR1_4.veh", "GTR1_5.dds", "GTR1_5.veh", "GTR1_54.dds", "GTR1_54.veh", "GTR1_54window.dds",
    "GTR1_55.dds", "GTR1_55.veh", "GTR1_55helmet.dds", "GTR1_55window.dds",
    /* GameData/Vehicles/Panoz/EspGTR1/Larbre Competition */
    "GTP_11.veh", "GTP_86.veh", "GTR1_11.dds", "GTR1_86.dds",
    /* GameData/Vehicles/Panoz/EspGTR1/PANOZ MOTORSPORT INC */
    "GTR1_07.dds", "GTR1_07.veh", "GTR1_07window.dds", "GTR1_44.dds", "GTR1_44.veh", "GTR1_44helmet.dds",
    "GTR1_44window.dds", "GTR1_45.dds", "GTR1_45.veh", "GTR1_45window.dds", "GTR1_46.dds", "GTR1_46.veh",
    "GTR1_46window.dds", "GTR1_66.dds", "GTR1_66.veh", "GTR1_66helmet.dds", "GTR1_66window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/MendezRacing */
    "GTS_10.dds", "GTS_10.veh", "GTS_10window.dds", "GTS_11.dds", "GTS_11.veh", "GTS_11window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/PanozRacingSchool */
    "GTS_30.dds", "GTS_30.veh", "GTS_30window.dds", "GTS_31.dds", "GTS_31.veh", "GTS_31window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/RacingFP */
    "GTS_03.dds", "GTS_03.veh", "GTS_03window.dds", "GTS_04.dds", "GTS_04.veh", "GTS_04window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/Riders */
    "GTS_08.dds", "GTS_08.veh", "GTS_08window.dds", "GTS_09.dds", "GTS_09.veh", "GTS_09window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/RoadRunners */
    "GTS_12.dds", "GTS_12.veh", "GTS_12window.dds", "GTS_13.dds", "GTS_13.veh", "GTS_13window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/TeamAmerica */
    "GTS_14.dds", "GTS_14.veh", "GTS_14window.dds", "GTS_15.dds", "GTS_15.veh", "GTS_15window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/TeamEgham */
    "GTS_01.dds", "GTS_01.veh", "GTS_01window.dds", "GTS_02.dds", "GTS_02.veh", "GTS_02window.dds",
    /* GameData/Vehicles/Panoz/EspGTS/TeamRD */
    "GTS_05.dds", "GTS_05.veh", "GTS_05window.dds", "GTS_06.dds", "GTS_06.veh", "GTS_06window.dds",
    /* GameData/Vehicles/Panoz/EspJRD */
    "EspJRD_CabrioGrey.veh", "EspJRD_CabrioRed.veh", "EspJRD_CoupeGrey.veh", "EspJRD_CoupeRed.veh",
    "EspJRD_CoupeShiny.veh", "EspJRD_grey.dds", "EspJRD_greyHelmet.dds", "EspJRD_Red.dds", "EspJRD_RedHelmet.dds",
    "EspJRD_Shiny.dds", "EspJRD_ShinyHelmet.dds", "JRD_CabrioShiny.veh",
    /* GameData/Vehicles/Rayzor */
    "Lienz_RHC.svm", "rayzor.mas", "RC.hdv", "RC.sfx", "RC_alum_Upgrades.ini", "RC_cams.cam", "RC_cockpitinfo.ini",
    "RC_engine.ini", "RC_Gears.ini", "RC_gold_Upgrades.ini", "RC_grap_Upgrades.ini", "RC_HeadPhysics.ini",
    "RC_Spinner.gen", "RC_Susp.pm", "RC_Tires_lvl1.tbc", "RC_Tires_lvl2.tbc", "RC_Tires_lvl3.tbc", "RC_upgrades.gen",
    /* GameData/Vehicles/Rayzor/RC1 */
    "Lienzlogo.tga",
    /* GameData/Vehicles/Rayzor/RC1/Axian */
    "Axian_31.dds", "Axian_31.veh",
    /* GameData/Vehicles/Rayzor/RC1/Evo1 */
    "Evo1_41.dds", "Evo1_41.veh",
    /* GameData/Vehicles/Rayzor/RC1/LaFontaine */
    "LaFontaine_51.dds", "LaFontaine_51.veh",
    /* GameData/Vehicles/Rayzor/RC1/Lunara */
    "Lunara_21.dds", "Lunara_21.veh",
    /* GameData/Vehicles/Rayzor/RC2 */
    "Lienzlogo.tga",
    /* GameData/Vehicles/Rayzor/RC2/Kodi */
    "Kodi_60.dds", "Kodi_60.veh",
    /* GameData/Vehicles/Rayzor/RC2/LaFontaine */
    "LaFontaine_50.dds", "LaFontaine_50.veh",
    /* GameData/Vehicles/Rayzor/RC2/Lunara */
    "Lunara_20.dds", "Lunara_20.veh",
    /* GameData/Vehicles/Rayzor/RC3/Axian */
    "Axian_30.dds", "Axian_30.veh",
    /* GameData/Vehicles/Rayzor/RC3/Evo1 */
    "Evo1_40.dds", "Evo1_40.veh",
    /* GameData/Vehicles/Rayzor/RC3/Kodi */
    "Kodi_61.dds", "Kodi_61.veh",
    /* GameData/Vehicles/rF3 */
    "rF3.gen", "rF3.hdv", "rF3.mas", "rF3.sfx", "rF3_cam.cam", "rF3_cockpitinfo.ini", "rF3_damage.ini",
    "rF3_engine.ini", "rF3_Gears.ini", "rF3_Spinner.gen", "rF3_susp.pm", "rF3_Tires.tbc", "rF3_Upgrades.ini",
    "Vview.scn",
    /* GameData/Vehicles/rF3/Squadra Una */
    "rF305.dds", "rF305.txt", "rF305.veh", "rF305arms.dds", "rF305driver.dds", "rF305helmet.dds", "rF306.dds",
    "rF306.txt", "rF306.veh", "rF306arms.dds", "rF306driver.dds", "rF306helmet.dds",
    /* GameData/Vehicles/rF3/TEAM +octane */
    "rF301.dds", "rF301.txt", "rF301.veh", "rF301arms.dds", "rF301driver.dds", "rF301helmet.dds", "rF302.dds",
    "rF302.txt", "rF302.veh", "rF302arms.dds", "rF302driver.dds", "rF302helmet.dds",
    /* GameData/Vehicles/rF3/TEAM Arturo */
    "rF311.dds", "rF311.txt", "rF311.veh", "rF311arms.dds", "rF311driver.dds", "rF311helmet.dds", "rF312.dds",
    "rF312.txt", "rF312.veh", "rF312arms.dds", "rF312driver.dds", "rF312helmet.dds",
    /* GameData/Vehicles/rF3/TEAM grey */
    "rF317.dds", "rF317.txt", "rF317.veh", "rF317arms.dds", "rF317driver.dds", "rF317helmet.dds",
    /* GameData/Vehicles/rF3/TEAM HENRIK */
    "rF303.dds", "rF303.txt", "rF303.veh", "rF303arms.dds", "rF303driver.dds", "rF303helmet.dds", "rF304.dds",
    "rF304.txt", "rF304.veh", "rF304arms.dds", "rF304driver.dds", "rF304helmet.dds",
    /* GameData/Vehicles/rF3/TEAM ISI */
    "rF315.dds", "rF315.txt", "rF315.veh", "rF315arms.dds", "rF315driver.dds", "rF315helmet.dds", "rF316.dds",
    "rF316.txt", "rF316.veh", "rF316arms.dds", "rF316driver.dds", "rF316helmet.dds",
    /* GameData/Vehicles/rF3/TEAM Mazzotti */
    "rF313.dds", "rF313.txt", "rF313.veh", "rF313arms.dds", "rF313driver.dds", "rF313helmet.dds",
    /* GameData/Vehicles/rF3/TEAM OSAKA */
    "rF309.dds", "rF309.txt", "rF309.veh", "rF309arms.dds", "rF309driver.dds", "rF309helmet.dds",
    /* GameData/Vehicles/rF3/TEAM red */
    "rF319.dds", "rF319.txt", "rF319.veh", "rF319arms.dds", "rF319driver.dds", "rF319helmet.dds",
    /* GameData/Vehicles/rF3/TEAM rfactor */
    "rF321.dds", "rF321.txt", "rF321.veh", "rF321arms.dds", "rF321driver.dds", "rF321helmet.dds", "rF322.dds",
    "rF322.txt", "rF322.veh", "rF322arms.dds", "rF322driver.dds", "rF322helmet.dds",
    /* GameData/Vehicles/rF3/TEAM WY */
    "rF307.dds", "rF307.txt", "rF307.veh", "rF307arms.dds", "rF307driver.dds", "rF307helmet.dds",
    /* GameData/Vehicles/Rhez/2005Rhez */
    "Rhez.hdv", "Rhez.MAS", "rhez.sfx", "Rhez_cams.cam", "Rhez_cockpitinfo.ini", "Rhez_engine.ini", "Rhez_Gears.ini",
    "rhez_spinner.gen", "rhez_suspbase.pm", "rhez_suspupgrade.pm", "Rhez_tires_lvl1.tbc", "Rhez_tires_lvl2.tbc",
    "Rhez_Tires_lvl3.tbc", "Rhez_upgrades.gen", "Rhez_Upgrades.ini",
    /* GameData/Vehicles/Rhez/2005Rhez/GT1/Greene */
    "Greene_17.dds", "Greene_17.txt", "Greene_17.veh", "Greene_18.dds", "Greene_18.txt", "Greene_18.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT1/JS */
    "JS_19.dds", "JS_19.txt", "JS_19.veh", "JS_20.dds", "JS_20.txt", "JS_20.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT1/VAULT */
    "VAM_23.dds", "VAM_23.txt", "VAM_23.veh", "VAM_24.dds", "VAM_24.txt", "VAM_24.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT1/Xtreme */
    "Xtr_21.dds", "Xtr_21.txt", "Xtr_21.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT2/Apex */
    "Apex_13.dds", "Apex_13.txt", "Apex_13.veh", "Apex_14.dds", "Apex_14.txt", "Apex_14.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT2/LAM */
    "LAM_15.dds", "LAM_15.txt", "LAM_15.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT2/pHil Tech */
    "pHil_11.dds", "pHil_11.txt", "pHil_11.veh", "pHil_12.dds", "pHil_12.txt", "pHil_12.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT3/Team Blue */
    "BLU_07.DDS", "BLU_07.txt", "BLU_07.veh", "BLU_08.DDS", "BLU_08.txt", "BLU_08.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT3/Team White */
    "WHT_05.DDS", "WHT_05.txt", "WHT_05.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/GT3/Team Yellow */
    "YEL_09.DDS", "YEL_09.txt", "YEL_09.veh", "YEL_10.DDS", "YEL_10.txt", "YEL_10.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP */
    "SRGPlogo.tga",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/Campana */
    "Campa_27.dds", "Campa_27.txt", "Campa_27.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/Rfactor */
    "Rfactor_41.DDS", "Rfactor_41.txt", "Rfactor_41.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/shub */
    "shube_29.dds", "Shube_29.txt", "Shube_29.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/Skend */
    "Sken_30.dds", "Sken_30.txt", "Sken_30.veh", "Sken_30window.dds",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/Tbone */
    "Tbon_04.dds", "Tbon_04.txt", "Tbon_04.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/Team Black */
    "BLK_03.DDS", "BLK_03.txt", "BLK_03.veh", "BLK_04.DDS", "BLK_04.txt", "BLK_04.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/Team ISI */
    "ISI_35.DDS", "ISI_35.txt", "ISI_35.veh", "ISI_36.DDS", "ISI_36.txt", "ISI_36.veh",
    /* GameData/Vehicles/Rhez/2005Rhez/SRGP/Team Red */
    "Rd_01.DDS", "Rd_01.txt", "Rd_01.veh", "Rd_02.DDS", "Rd_02.txt", "Rd_02.veh",
    /* GameData/Vehicles/Rhez/2006Rhez */
    "Lienz_RHC.svm", "Rally_damage.ini", "Rhez06.hdv", "Rhez06.mas", "Rhez06.sfx", "Rhez06Race_engine.ini",
    "Rhez06_cams.cam", "Rhez06_cockpitinfo.ini", "Rhez06_engine.ini", "Rhez06_Gears.ini", "Rhez06_HeadPhysics.ini",
    "Rhez06_Spinner.gen", "Rhez06_Susp.pm", "Rhez06_Tires_lvl1.tbc", "Rhez06_Tires_lvl2.tbc", "Rhez06_Tires_lvl3.tbc",
    "Rhez06_upgrades.gen", "Rhez06_Upgrades.ini",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT1/RhezRC_09 */
    "RhezRC_09.dds", "RhezRC_09.txt", "RhezRC_09.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT1/RhezRC_10 */
    "RhezRC_10.dds", "RhezRC_10.txt", "RhezRC_10.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT1/RhezRC_11 */
    "RhezRC_11.dds", "RhezRC_11.txt", "RhezRC_11.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT2/RhezRC_05 */
    "RhezRC_05.dds", "RhezRC_05.txt", "RhezRC_05.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT2/RhezRC_06 */
    "RhezRC_06.dds", "RhezRC_06.txt", "RhezRC_06.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT2/RhezRC_07 */
    "RhezRC_07.dds", "RhezRC_07.txt", "RhezRC_07.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT3/RhezRC_01 */
    "RhezRC_01.dds", "RhezRC_01.txt", "RhezRC_01.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT3/RhezRC_02 */
    "RhezRC_02.dds", "RhezRC_02.txt", "RhezRC_02.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGT3/RhezRC_03 */
    "RhezRC_03.dds", "RhezRC_03.txt", "RhezRC_03.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGTQ/RhezRC_04 */
    "RhezRC_04.dds", "RhezRC_04.txt", "RhezRC_04.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGTQ/RhezRC_08 */
    "RhezRC_08.dds", "RhezRC_08.txt", "RhezRC_08.veh",
    /* GameData/Vehicles/Rhez/2006Rhez/RGTQ/RhezRC_12 */
    "RhezRC_12.dds", "RhezRC_12.txt", "RhezRC_12.veh",
    /* GameData/Vehicles/rTrainer */
    "Orchard Lake Oval.svm", "R-Trainerlogo.tga", "rFactor Academy Racericon.tga", "rTrainer_cam.cam", "Trainer.hdv",
    "TRAINER.MAS", "Trainer.sfx", "Trainer_A.gen", "Trainer_A_Spinner.gen", "Trainer_B.gen", "Trainer_B_Spinner.gen",
    "Trainer_C.gen", "Trainer_cockpitinfo.ini", "Trainer_C_Spinner.gen", "Trainer_D.gen", "Trainer_damage.ini",
    "Trainer_D_Spinner.gen", "Trainer_E.gen", "Trainer_engine.ini", "Trainer_E_Spinner.gen", "Trainer_F.gen",
    "Trainer_F_Spinner.gen", "Trainer_Gears.ini", "Trainer_susp.pm", "Trainer_Tires_lvl1.tbc",
    "Trainer_Tires_lvl2.tbc", "Trainer_Upgrades.ini",
    /* GameData/Vehicles/rTrainer/All_Teams */
    "a_Trainer01.veh", "a_Trainer02.veh", "a_Trainer03.veh", "a_Trainer04.veh", "a_Trainer05.veh", "a_Trainer06.veh",
    "a_Trainer07.veh", "a_Trainer08.veh", "a_Trainer09.veh", "a_Trainer10.veh", "a_Trainer11.veh", "a_Trainer12.veh",
    "r_Trainer01.dds", "r_Trainer01.txt", "r_Trainer01.veh", "r_Trainer02.dds", "r_Trainer02.txt", "r_Trainer02.veh",
    "r_Trainer03.dds", "r_Trainer03.txt", "r_Trainer03.veh", "r_Trainer04.dds", "r_Trainer04.txt", "r_Trainer04.veh",
    "r_Trainer05.dds", "r_Trainer05.txt", "r_Trainer05.veh", "r_Trainer06.dds", "r_Trainer06.txt", "r_Trainer06.veh",
    "r_Trainer07.dds", "r_Trainer07.txt", "r_Trainer07.veh", "r_Trainer08.dds", "r_Trainer08.txt", "r_Trainer08.veh",
    "r_Trainer09.dds", "r_Trainer09.txt", "r_Trainer09.veh", "r_Trainer10.dds", "r_Trainer10.txt", "r_Trainer10.veh",
    "r_Trainer11.dds", "r_Trainer11.txt", "r_Trainer11.veh", "r_Trainer12.dds", "r_Trainer12.txt", "r_Trainer12.veh",
    /* GameData/Vehicles/Venom */
    "DC.hdv", "DC.sfx", "DC_Alum_Upgrades.ini", "DC_cams.cam", "DC_cockpitinfo.ini", "DC_engine.ini", "DC_Gears.ini",
    "DC_Gold_Upgrades.ini", "DC_Grap_Upgrades.ini", "DC_HeadPhysics.ini", "DC_Spinner.gen", "DC_Susp.pm",
    "DC_Tires_lvl1.tbc", "DC_Tires_lvl2.tbc", "DC_Tires_lvl3.tbc", "DC_upgrades.gen", "Lienz_RHC.svm", "Venom.mas",
    /* GameData/Vehicles/Venom/RC1/JMX */
    "JMX_28.dds", "JMX_28.veh",
    /* GameData/Vehicles/Venom/RC1/RisingSun */
    "RisingSun_59.dds", "RisingSun_59.VEH",
    /* GameData/Vehicles/Venom/RC1/Synergy */
    "Synergy_76.dds", "Synergy_76.VEH",
    /* GameData/Vehicles/Venom/RC2/Duisburg */
    "Duisburg_69.dds", "Duisburg_69.veh",
    /* GameData/Vehicles/Venom/RC2/JMX */
    "JMX_27.dds", "JMX_27.veh",
    /* GameData/Vehicles/Venom/RC2/Synergy */
    "Synergy_75.dds", "Synergy_75.veh",
    /* GameData/Vehicles/Venom/RC3/Duisburg */
    "Duisburg_68.dds", "Duisburg_68.veh",
    /* GameData/Vehicles/Venom/RC3/RisingSun */
    "RisingSun_58.dds", "RisingSun_58.veh",
    /* GameData/Vehicles/ZR */
    "ZR.hdv", "ZR.MAS", "ZR.sfx", "ZR_cams.cam", "ZR_cockpitinfo.ini", "ZR_engine.ini", "ZR_Gears.ini",
    "ZR_Spinner.gen", "ZR_susp.pm", "ZR_Tires_lvl1.tbc", "ZR_Tires_lvl2.tbc", "ZR_Tires_lvl3.tbc", "ZR_upgrades.gen",
    "ZR_Upgrades.ini",
    /* GameData/Vehicles/ZR/SRGP */
    "SRGPlogo.tga",
    /* GameData/Vehicles/ZR/SRGP/Campana */
    "Camp_27.dds", "Camp_27.txt", "Camp_27.veh",
    /* GameData/Vehicles/ZR/SRGP/DRD */
    "DRD_ZR25.dds", "DRD_ZR25.txt", "DRD_ZR25.veh",
    /* GameData/Vehicles/ZR/SRGP/RFACTOR */
    "rft_01.dds", "rft_01.txt", "rft_01.veh", "rft_02.dds", "rft_02.txt", "rft_02.veh",
    /* GameData/Vehicles/ZR/SRGP/Shub */
    "Shub_29.dds", "Shub_29.txt", "Shub_29.veh",
    /* GameData/Vehicles/ZR/SRGP/Skend */
    "Skend_30.dds", "Skend_30.txt", "Skend_30.veh",
    /* GameData/Vehicles/ZR/SRGP/Tbone */
    "Tbone_04.dds", "Tbone_04.txt", "TBONE_04.veh",
    /* GameData/Vehicles/ZR/SRGP/TEAM_AMERICA */
    "AMR_46.dds", "AMR_46.txt", "AMR_46.veh",
    /* GameData/Vehicles/ZR/SRGP/Team_Green */
    "GRN_07.dds", "GRN_07.txt", "GRN_07.veh", "GRN_08.dds", "GRN_08.txt", "GRN_08.veh", "GRN_08_logitech.dds",
    /* GameData/Vehicles/ZR/SRGP/Team_Yellow */
    "YLO_09.dds", "YLO_09.txt", "YLO_09.veh",
    /* GameData/Vehicles/ZR/TypeA/Team_ Red */
    "Red_01.dds", "Red_01.txt", "Red_01.veh", "Red_02.dds", "Red_02.txt", "Red_02.veh",
    /* GameData/Vehicles/ZR/TypeA/Team_Blue */
    "Blu_03.DDS", "Blu_03.txt", "Blu_03.veh", "Blu_04.dds", "Blu_04.txt", "Blu_04.veh",
    /* GameData/Vehicles/ZR/TypeA/Team_Gray */
    "GRY_05.DDS", "GRY_05.txt", "GRY_05.veh", "GRY_06.dds", "GRY_06.txt", "GRY_06.veh",
    /* GameData/Vehicles/ZR/TypeM/Blue_Laser */
    "BL_13.dds", "BL_13.txt", "BL_13.veh", "BL_14.dds", "BL_14.txt", "BL_14.veh",
    /* GameData/Vehicles/ZR/TypeM/ISM */
    "ISM_15.dds", "ISM_15.txt", "ISM_15.veh", "ISM_16.dds", "ISM_16.txt", "ISM_16.veh",
    /* GameData/Vehicles/ZR/TypeM/Zone_Star */
    "ZS_11.dds", "ZS_11.txt", "ZS_11.veh", "ZS_12.dds", "ZS_12.txt", "ZS_12.veh",
    /* GameData/Vehicles/ZR/TypeZ/AutoSport */
    "AS_19.dds", "AS_19.txt", "AS_19.veh", "AS_20.dds", "AS_20.txt", "AS_20.veh",
    /* GameData/Vehicles/ZR/TypeZ/JS_Supply */
    "JS_21.dds", "JS_21.txt", "JS_21.veh", "JS_22.dds", "JS_22.txt", "JS_22.veh",
    /* GameData/Vehicles/ZR/TypeZ/OrangeCrush */
    "OC_17.dds", "OC_17.txt", "OC_17.veh", "OC_18.dds", "OC_18.txt", "OC_18.veh",
    /* GameData/Vehicles/ZR/TypeZ/Vault */
    "VOM_23.dds", "VOM_23.txt", "VOM_23.veh", "VOM_24.dds", "VOM_24.txt", "VOM_24.veh",
    /* rFm */
    "ANY_DEV_ONLY.rfm", "ANY_DEV_ONLY.tga", "ANY_DEV_ONLY_logo.tga", "Lienz2006.rfm", "Lienz2006.tga",
    "Lienz2006_logo.tga", "NSCRS06.rfm", "NSCRS06.tga", "NSCRS06_logo.tga", "OWChallenge06.bik", "OWChallenge06.rfm",
    "OWChallenge06.tga", "OWChallenge06_logo.tga", "Panoz.rfm", "Panoz.tga", "Panoz_logo.tga", "SRGrandPrix05.bik",
    "SRGrandPrix05.rfm", "SRGrandPrix05.tga", "SRGrandPrix05_logo.tga",
};
const int k_stock_file_n = (int)(sizeof(k_stock_files) / sizeof(k_stock_files[0]));

/* Each folder's whole path from the game's root, by that path in ASCII capitals, and its files in k_stock_files. */
const StockDir k_stock_dirs[] = {
    {"GameData/Locations", 0, 2},
    {"GameData/Locations/Barcelona", 2, 3},
    {"GameData/Locations/Barcelona/Barcelona_GP", 5, 7},
    {"GameData/Locations/Brianza", 12, 4},
    {"GameData/Locations/Brianza/Brianza_Full", 16, 8},
    {"GameData/Locations/Brianza/Brianza_HistA", 24, 8},
    {"GameData/Locations/Brianza/Brianza_HistB", 32, 8},
    {"GameData/Locations/Brianza/Brianza_ItalianGP", 40, 8},
    {"GameData/Locations/Brianza/Brianza_JR", 48, 8},
    {"GameData/Locations/Brianza/Brianza_Oval", 56, 8},
    {"GameData/Locations/Essington", 64, 2},
    {"GameData/Locations/Essington/Essington_Long", 66, 7},
    {"GameData/Locations/Jacksonville", 73, 2},
    {"GameData/Locations/Jacksonville/Jacksonville500", 75, 7},
    {"GameData/Locations/Jiading", 82, 4},
    {"GameData/Locations/Jiading/China_West_Long", 86, 7},
    {"GameData/Locations/Jiading/China_West_Short", 93, 7},
    {"GameData/Locations/Jiading/Chinese_GP", 100, 7},
    {"GameData/Locations/Joesville", 107, 3},
    {"GameData/Locations/Joesville/JoesVille_Speedway", 110, 7},
    {"GameData/Locations/Lienz", 117, 4},
    {"GameData/Locations/Lienz/Lienz_24H", 121, 8},
    {"GameData/Locations/Lienz/Lienz_Foothills", 129, 8},
    {"GameData/Locations/Lienz/Lienz_GP", 137, 8},
    {"GameData/Locations/Lienz/Lienz_InnerCity", 145, 8},
    {"GameData/Locations/Lienz/Lienz_MiniGP", 153, 8},
    {"GameData/Locations/Lienz/Lienz_RHC", 161, 8},
    {"GameData/Locations/Mills", 169, 3},
    {"GameData/Locations/Mills/Mills_Long", 172, 7},
    {"GameData/Locations/Mills/Mills_Long_Rev", 179, 7},
    {"GameData/Locations/Mills/Mills_Short", 186, 7},
    {"GameData/Locations/Montreal", 193, 3},
    {"GameData/Locations/Montreal/Montreal_GP", 196, 7},
    {"GameData/Locations/Northamptonshire", 203, 3},
    {"GameData/Locations/Northamptonshire/NAS_BritishGP", 206, 8},
    {"GameData/Locations/Northamptonshire/NAS_International", 214, 8},
    {"GameData/Locations/Northamptonshire/NAS_National", 222, 8},
    {"GameData/Locations/Nuerburg", 230, 3},
    {"GameData/Locations/Nuerburg/Nuer_EuropeanGP", 233, 7},
    {"GameData/Locations/Nuerburg/Nuer_Sprint", 240, 8},
    {"GameData/Locations/OrchardLake", 248, 3},
    {"GameData/Locations/OrchardLake/Orchard_Lake_Oval", 251, 7},
    {"GameData/Locations/OrchardLake/Orchard_Lake_RC", 258, 7},
    {"GameData/Locations/Sardian_Heights", 265, 2},
    {"GameData/Locations/Sardian_Heights/S_Heights_Long", 267, 7},
    {"GameData/Locations/Sardian_Heights/S_Heights_Short", 274, 7},
    {"GameData/Locations/Toban", 281, 3},
    {"GameData/Locations/Toban/Toban_Long", 284, 7},
    {"GameData/Locations/Toban/Toban_Long_24", 291, 7},
    {"GameData/Locations/Toban/Toban_Long_Rev", 298, 7},
    {"GameData/Locations/Toban/Toban_Short", 305, 7},
    {"GameData/Locations/Toban/Toban_Short_Rev", 312, 7},
    {"GameData/Talent", 319, 300},
    {"GameData/Vehicles", 619, 11},
    {"GameData/Vehicles/FBMW07", 630, 15},
    {"GameData/Vehicles/FBMW07/SAUBER", 645, 9},
    {"GameData/Vehicles/FormulaIS", 654, 0},
    {"GameData/Vehicles/FormulaIS/Season_2006", 654, 17},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams", 671, 0},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/BALLRACING", 671, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/DUISBURG", 685, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/Green Panther", 699, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/GROENING", 713, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/LUCASPRO", 727, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/MILLER", 741, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/PEALLE", 755, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/RFACTOR", 769, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/SILVERWINGS", 783, 14},
    {"GameData/Vehicles/FormulaIS/Season_2006/All_Teams/Z", 797, 14},
    {"GameData/Vehicles/Hammer", 811, 14},
    {"GameData/Vehicles/Hammer/Hammer6", 825, 0},
    {"GameData/Vehicles/Hammer/Hammer6/Dapony_Auto_Parts", 825, 7},
    {"GameData/Vehicles/Hammer/Hammer6/Detroit_Racing", 832, 11},
    {"GameData/Vehicles/Hammer/Hammer6/Viperpainter", 843, 11},
    {"GameData/Vehicles/Hammer/HammerCompR", 854, 0},
    {"GameData/Vehicles/Hammer/HammerCompR/Black_Ice", 854, 6},
    {"GameData/Vehicles/Hammer/HammerCompR/Vault", 860, 11},
    {"GameData/Vehicles/Hammer/HammerCompR/West_Texas", 871, 11},
    {"GameData/Vehicles/Hammer/HammerGT", 882, 0},
    {"GameData/Vehicles/Hammer/HammerGT/Banky_Racing", 882, 5},
    {"GameData/Vehicles/Hammer/HammerGT/Red_Square", 887, 11},
    {"GameData/Vehicles/Hammer/HammerGT/Team_Spanner", 898, 9},
    {"GameData/Vehicles/Hammer/SRGP", 907, 1},
    {"GameData/Vehicles/Hammer/SRGP/Campana", 908, 5},
    {"GameData/Vehicles/Hammer/SRGP/DRD", 913, 5},
    {"GameData/Vehicles/Hammer/SRGP/ImageSpace_Racing", 918, 6},
    {"GameData/Vehicles/Hammer/SRGP/Ronin_Works", 924, 12},
    {"GameData/Vehicles/Hammer/SRGP/Shub", 936, 5},
    {"GameData/Vehicles/Hammer/SRGP/Skend", 941, 5},
    {"GameData/Vehicles/Hammer/SRGP/Tbone", 946, 6},
    {"GameData/Vehicles/Howston", 952, 14},
    {"GameData/Vehicles/Howston/GP1", 966, 0},
    {"GameData/Vehicles/Howston/GP1/JS Supply", 966, 8},
    {"GameData/Vehicles/Howston/GP1/TCI", 974, 6},
    {"GameData/Vehicles/Howston/GP1/Xtreme DDF", 980, 6},
    {"GameData/Vehicles/Howston/GP2", 986, 0},
    {"GameData/Vehicles/Howston/GP2/Eastern", 986, 6},
    {"GameData/Vehicles/Howston/GP2/Global", 992, 6},
    {"GameData/Vehicles/Howston/GP2/OutDoor", 998, 6},
    {"GameData/Vehicles/Howston/GP3", 1004, 0},
    {"GameData/Vehicles/Howston/GP3/Team Green", 1004, 3},
    {"GameData/Vehicles/Howston/GP3/Team White", 1007, 6},
    {"GameData/Vehicles/Howston/GP3/Team Yellow", 1013, 3},
    {"GameData/Vehicles/Howston/SRGP", 1016, 1},
    {"GameData/Vehicles/Howston/SRGP/Campana", 1017, 2},
    {"GameData/Vehicles/Howston/SRGP/DRD", 1019, 3},
    {"GameData/Vehicles/Howston/SRGP/SAI", 1022, 3},
    {"GameData/Vehicles/Howston/SRGP/Shub", 1025, 2},
    {"GameData/Vehicles/Howston/SRGP/Skend", 1027, 3},
    {"GameData/Vehicles/Howston/SRGP/Tbone", 1030, 2},
    {"GameData/Vehicles/Howston/SRGP/Team Blue", 1032, 2},
    {"GameData/Vehicles/Howston/SRGP/Team Red", 1034, 2},
    {"GameData/Vehicles/Howston/SRGP/Team Silver", 1036, 2},
    {"GameData/Vehicles/NationalStockCar", 1038, 0},
    {"GameData/Vehicles/NationalStockCar/Season_2006", 1038, 23},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial", 1061, 1},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_01", 1062, 4},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_1", 1066, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_11", 1069, 4},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_14", 1073, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_15", 1076, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_18", 1079, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_20", 1082, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_24", 1085, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_25", 1088, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_27", 1091, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_29", 1094, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_36", 1097, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_4", 1100, 4},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_48", 1104, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Centennial/NSC06_8", 1107, 4},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar", 1111, 1},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_0", 1112, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_16", 1115, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_17", 1118, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_21", 1121, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_23", 1124, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_26", 1127, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_32", 1130, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_6", 1133, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Edgar/NSC06_99", 1136, 4},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan", 1140, 1},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_10", 1141, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_12", 1144, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_19", 1147, 4},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_2", 1151, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_22", 1154, 4},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_40", 1158, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_41", 1161, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_43", 1164, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_45", 1167, 3},
    {"GameData/Vehicles/NationalStockCar/Season_2006/Titan/NSC06_9", 1170, 3},
    {"GameData/Vehicles/PaceCar", 1173, 0},
    {"GameData/Vehicles/PaceCar/Hammer_PC", 1173, 8},
    {"GameData/Vehicles/PaceCar/Panoz_PC", 1181, 12},
    {"GameData/Vehicles/Panoz", 1193, 126},
    {"GameData/Vehicles/Panoz/Esp", 1319, 8},
    {"GameData/Vehicles/Panoz/EspALMS", 1327, 0},
    {"GameData/Vehicles/Panoz/EspALMS/AmericanMotors", 1327, 6},
    {"GameData/Vehicles/Panoz/EspALMS/FPerformance", 1333, 6},
    {"GameData/Vehicles/Panoz/EspALMS/GRD Racing", 1339, 6},
    {"GameData/Vehicles/Panoz/EspALMS/LightspeedRacing", 1345, 6},
    {"GameData/Vehicles/Panoz/EspALMS/MULTIMATIC", 1351, 11},
    {"GameData/Vehicles/Panoz/EspALMS/PaulSmithRacing", 1362, 6},
    {"GameData/Vehicles/Panoz/EspALMS/Pierson", 1368, 6},
    {"GameData/Vehicles/Panoz/EspALMS/PTG", 1374, 6},
    {"GameData/Vehicles/Panoz/EspALMS/TeamLNT", 1380, 13},
    {"GameData/Vehicles/Panoz/EspGT", 1393, 8},
    {"GameData/Vehicles/Panoz/EspGTLM", 1401, 8},
    {"GameData/Vehicles/Panoz/EspGTR1", 1409, 0},
    {"GameData/Vehicles/Panoz/EspGTR1/DAMS", 1409, 13},
    {"GameData/Vehicles/Panoz/EspGTR1/David Price Racing", 1422, 11},
    {"GameData/Vehicles/Panoz/EspGTR1/Larbre Competition", 1433, 4},
    {"GameData/Vehicles/Panoz/EspGTR1/PANOZ MOTORSPORT INC", 1437, 17},
    {"GameData/Vehicles/Panoz/EspGTS", 1454, 0},
    {"GameData/Vehicles/Panoz/EspGTS/MendezRacing", 1454, 6},
    {"GameData/Vehicles/Panoz/EspGTS/PanozRacingSchool", 1460, 6},
    {"GameData/Vehicles/Panoz/EspGTS/RacingFP", 1466, 6},
    {"GameData/Vehicles/Panoz/EspGTS/Riders", 1472, 6},
    {"GameData/Vehicles/Panoz/EspGTS/RoadRunners", 1478, 6},
    {"GameData/Vehicles/Panoz/EspGTS/TeamAmerica", 1484, 6},
    {"GameData/Vehicles/Panoz/EspGTS/TeamEgham", 1490, 6},
    {"GameData/Vehicles/Panoz/EspGTS/TeamRD", 1496, 6},
    {"GameData/Vehicles/Panoz/EspJRD", 1502, 12},
    {"GameData/Vehicles/Rayzor", 1514, 18},
    {"GameData/Vehicles/Rayzor/RC1", 1532, 1},
    {"GameData/Vehicles/Rayzor/RC1/Axian", 1533, 2},
    {"GameData/Vehicles/Rayzor/RC1/Evo1", 1535, 2},
    {"GameData/Vehicles/Rayzor/RC1/LaFontaine", 1537, 2},
    {"GameData/Vehicles/Rayzor/RC1/Lunara", 1539, 2},
    {"GameData/Vehicles/Rayzor/RC2", 1541, 1},
    {"GameData/Vehicles/Rayzor/RC2/Kodi", 1542, 2},
    {"GameData/Vehicles/Rayzor/RC2/LaFontaine", 1544, 2},
    {"GameData/Vehicles/Rayzor/RC2/Lunara", 1546, 2},
    {"GameData/Vehicles/Rayzor/RC3", 1548, 0},
    {"GameData/Vehicles/Rayzor/RC3/Axian", 1548, 2},
    {"GameData/Vehicles/Rayzor/RC3/Evo1", 1550, 2},
    {"GameData/Vehicles/Rayzor/RC3/Kodi", 1552, 2},
    {"GameData/Vehicles/rF3", 1554, 14},
    {"GameData/Vehicles/rF3/Squadra Una", 1568, 12},
    {"GameData/Vehicles/rF3/TEAM +octane", 1580, 12},
    {"GameData/Vehicles/rF3/TEAM Arturo", 1592, 12},
    {"GameData/Vehicles/rF3/TEAM grey", 1604, 6},
    {"GameData/Vehicles/rF3/TEAM HENRIK", 1610, 12},
    {"GameData/Vehicles/rF3/TEAM ISI", 1622, 12},
    {"GameData/Vehicles/rF3/TEAM Mazzotti", 1634, 6},
    {"GameData/Vehicles/rF3/TEAM OSAKA", 1640, 6},
    {"GameData/Vehicles/rF3/TEAM red", 1646, 6},
    {"GameData/Vehicles/rF3/TEAM rfactor", 1652, 12},
    {"GameData/Vehicles/rF3/TEAM WY", 1664, 6},
    {"GameData/Vehicles/Rhez", 1670, 0},
    {"GameData/Vehicles/Rhez/2005Rhez", 1670, 15},
    {"GameData/Vehicles/Rhez/2005Rhez/GT1", 1685, 0},
    {"GameData/Vehicles/Rhez/2005Rhez/GT1/Greene", 1685, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/GT1/JS", 1691, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/GT1/VAULT", 1697, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/GT1/Xtreme", 1703, 3},
    {"GameData/Vehicles/Rhez/2005Rhez/GT2", 1706, 0},
    {"GameData/Vehicles/Rhez/2005Rhez/GT2/Apex", 1706, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/GT2/LAM", 1712, 3},
    {"GameData/Vehicles/Rhez/2005Rhez/GT2/pHil Tech", 1715, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/GT3", 1721, 0},
    {"GameData/Vehicles/Rhez/2005Rhez/GT3/Team Blue", 1721, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/GT3/Team White", 1727, 3},
    {"GameData/Vehicles/Rhez/2005Rhez/GT3/Team Yellow", 1730, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP", 1736, 1},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/Campana", 1737, 3},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/Rfactor", 1740, 3},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/shub", 1743, 3},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/Skend", 1746, 4},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/Tbone", 1750, 3},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/Team Black", 1753, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/Team ISI", 1759, 6},
    {"GameData/Vehicles/Rhez/2005Rhez/SRGP/Team Red", 1765, 6},
    {"GameData/Vehicles/Rhez/2006Rhez", 1771, 18},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT1", 1789, 0},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT1/RhezRC_09", 1789, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT1/RhezRC_10", 1792, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT1/RhezRC_11", 1795, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT2", 1798, 0},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT2/RhezRC_05", 1798, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT2/RhezRC_06", 1801, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT2/RhezRC_07", 1804, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT3", 1807, 0},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT3/RhezRC_01", 1807, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT3/RhezRC_02", 1810, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGT3/RhezRC_03", 1813, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGTQ", 1816, 0},
    {"GameData/Vehicles/Rhez/2006Rhez/RGTQ/RhezRC_04", 1816, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGTQ/RhezRC_08", 1819, 3},
    {"GameData/Vehicles/Rhez/2006Rhez/RGTQ/RhezRC_12", 1822, 3},
    {"GameData/Vehicles/rTrainer", 1825, 27},
    {"GameData/Vehicles/rTrainer/All_Teams", 1852, 48},
    {"GameData/Vehicles/Venom", 1900, 18},
    {"GameData/Vehicles/Venom/RC1", 1918, 0},
    {"GameData/Vehicles/Venom/RC1/JMX", 1918, 2},
    {"GameData/Vehicles/Venom/RC1/RisingSun", 1920, 2},
    {"GameData/Vehicles/Venom/RC1/Synergy", 1922, 2},
    {"GameData/Vehicles/Venom/RC2", 1924, 0},
    {"GameData/Vehicles/Venom/RC2/Duisburg", 1924, 2},
    {"GameData/Vehicles/Venom/RC2/JMX", 1926, 2},
    {"GameData/Vehicles/Venom/RC2/Synergy", 1928, 2},
    {"GameData/Vehicles/Venom/RC3", 1930, 0},
    {"GameData/Vehicles/Venom/RC3/Duisburg", 1930, 2},
    {"GameData/Vehicles/Venom/RC3/RisingSun", 1932, 2},
    {"GameData/Vehicles/ZR", 1934, 14},
    {"GameData/Vehicles/ZR/SRGP", 1948, 1},
    {"GameData/Vehicles/ZR/SRGP/Campana", 1949, 3},
    {"GameData/Vehicles/ZR/SRGP/DRD", 1952, 3},
    {"GameData/Vehicles/ZR/SRGP/RFACTOR", 1955, 6},
    {"GameData/Vehicles/ZR/SRGP/Shub", 1961, 3},
    {"GameData/Vehicles/ZR/SRGP/Skend", 1964, 3},
    {"GameData/Vehicles/ZR/SRGP/Tbone", 1967, 3},
    {"GameData/Vehicles/ZR/SRGP/TEAM_AMERICA", 1970, 3},
    {"GameData/Vehicles/ZR/SRGP/Team_Green", 1973, 7},
    {"GameData/Vehicles/ZR/SRGP/Team_Yellow", 1980, 3},
    {"GameData/Vehicles/ZR/TypeA", 1983, 0},
    {"GameData/Vehicles/ZR/TypeA/Team_ Red", 1983, 6},
    {"GameData/Vehicles/ZR/TypeA/Team_Blue", 1989, 6},
    {"GameData/Vehicles/ZR/TypeA/Team_Gray", 1995, 6},
    {"GameData/Vehicles/ZR/TypeM", 2001, 0},
    {"GameData/Vehicles/ZR/TypeM/Blue_Laser", 2001, 6},
    {"GameData/Vehicles/ZR/TypeM/ISM", 2007, 6},
    {"GameData/Vehicles/ZR/TypeM/Zone_Star", 2013, 6},
    {"GameData/Vehicles/ZR/TypeZ", 2019, 0},
    {"GameData/Vehicles/ZR/TypeZ/AutoSport", 2019, 6},
    {"GameData/Vehicles/ZR/TypeZ/JS_Supply", 2025, 6},
    {"GameData/Vehicles/ZR/TypeZ/OrangeCrush", 2031, 6},
    {"GameData/Vehicles/ZR/TypeZ/Vault", 2037, 6},
    {"rFm", 2043, 20},
};
const int k_stock_dir_n = (int)(sizeof(k_stock_dirs) / sizeof(k_stock_dirs[0]));
