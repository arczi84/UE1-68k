//=============================================================================
// UnrealPerformanceMenu
// Amiga renderer options: the "Advanced Graphics" menu.
//=============================================================================
class UnrealPerformanceMenu expands UnrealMenu
	localized;

var bool bDetailTextures;
var bool bTextureFiltering;
var bool bVolumetricLighting;
var bool bShinySurfaces;
var bool bCoronas;
var bool bHighDetailActors;
var bool bNoLighting;
var int FOVIndex;      // 0 = Auto, else FOVValues[FOVIndex]
var int Anisotropy;    // 1 = off, 2..16; 0 = not available (MiniGL)
var int MaxAnisotropy;
var int MSAA;          // 0 or 4; -1 = not available (MiniGL)
var int FOVValues[6];

function ReadSettings()
{
	local string[32] S;
	local int i, Value, Best;

	bDetailTextures      = bool(PlayerOwner.ConsoleCommandResult("get ini:Engine.Engine.RenderDevice DetailTextures"));
	bTextureFiltering    = bool(PlayerOwner.ConsoleCommandResult("GetTextureFiltering"));
	bVolumetricLighting  = bool(PlayerOwner.ConsoleCommandResult("get ini:Engine.Engine.RenderDevice VolumetricLighting"));
	bShinySurfaces       = bool(PlayerOwner.ConsoleCommandResult("get ini:Engine.Engine.RenderDevice ShinySurfaces"));
	bCoronas             = bool(PlayerOwner.ConsoleCommandResult("get ini:Engine.Engine.RenderDevice Coronas"));
	bHighDetailActors    = bool(PlayerOwner.ConsoleCommandResult("get ini:Engine.Engine.RenderDevice HighDetailActors"));
	bNoLighting          = bool(PlayerOwner.ConsoleCommandResult("get ini:Engine.Engine.ViewportManager NoLighting"));

	S = PlayerOwner.ConsoleCommandResult("GetFOV");
	if ( S == "" || S == "Auto" )
		FOVIndex = 0;
	else
	{
		Value = int(S);
		FOVIndex = 1;
		Best = 1000;
		for ( i=1; i<6; i++ )
			if ( Abs(FOVValues[i] - Value) < Best )
			{
				Best = Abs(FOVValues[i] - Value);
				FOVIndex = i;
			}
	}

	S = PlayerOwner.ConsoleCommandResult("GetAnisotropy");
	if ( S == "" )
		Anisotropy = 0;
	else
		Anisotropy = int(S);
	MaxAnisotropy = int(PlayerOwner.ConsoleCommandResult("GetMaxAnisotropy"));

	S = PlayerOwner.ConsoleCommandResult("GetMSAA");
	if ( S == "" )
		MSAA = -1;
	else
		MSAA = int(S);
}

function ChangeFOV(int Dir)
{
	FOVIndex = FOVIndex + Dir;
	if ( FOVIndex < 0 )
		FOVIndex = 5;
	else if ( FOVIndex > 5 )
		FOVIndex = 0;
	if ( FOVIndex == 0 )
		PlayerOwner.ConsoleCommand("SetFOV Auto");
	else
		PlayerOwner.ConsoleCommand("SetFOV "$FOVValues[FOVIndex]);
}

function ChangeAnisotropy(int Dir)
{
	if ( Anisotropy <= 0 )
		return;
	if ( Dir > 0 )
	{
		Anisotropy = Anisotropy * 2;
		if ( Anisotropy > 16 || (MaxAnisotropy > 1 && Anisotropy > MaxAnisotropy) )
			Anisotropy = 1;
	}
	else
	{
		if ( Anisotropy <= 1 )
		{
			Anisotropy = 16;
			while ( MaxAnisotropy > 1 && Anisotropy > MaxAnisotropy )
				Anisotropy = Anisotropy / 2;
		}
		else
			Anisotropy = Anisotropy / 2;
	}
	PlayerOwner.ConsoleCommand("SetAnisotropy "$Anisotropy);
}

function bool ChangeSelection(int Dir)
{
	ReadSettings();

	if ( Selection == 1 )
	{
		bDetailTextures = !bDetailTextures;
		PlayerOwner.ConsoleCommand("set ini:Engine.Engine.RenderDevice DetailTextures "$bDetailTextures);
	}
	else if ( Selection == 2 )
	{
		bTextureFiltering = !bTextureFiltering;
		if ( bTextureFiltering )
			PlayerOwner.ConsoleCommand("SetTextureFiltering On");
		else
			PlayerOwner.ConsoleCommand("SetTextureFiltering Off");
	}
	else if ( Selection == 3 )
	{
		bVolumetricLighting = !bVolumetricLighting;
		PlayerOwner.ConsoleCommand("set ini:Engine.Engine.RenderDevice VolumetricLighting "$bVolumetricLighting);
	}
	else if ( Selection == 4 )
	{
		bShinySurfaces = !bShinySurfaces;
		PlayerOwner.ConsoleCommand("set ini:Engine.Engine.RenderDevice ShinySurfaces "$bShinySurfaces);
	}
	else if ( Selection == 5 )
	{
		bCoronas = !bCoronas;
		PlayerOwner.ConsoleCommand("set ini:Engine.Engine.RenderDevice Coronas "$bCoronas);
	}
	else if ( Selection == 6 )
	{
		bHighDetailActors = !bHighDetailActors;
		PlayerOwner.ConsoleCommand("set ini:Engine.Engine.RenderDevice HighDetailActors "$bHighDetailActors);
	}
	else if ( Selection == 7 )
	{
		bNoLighting = !bNoLighting;
		PlayerOwner.ConsoleCommand("set ini:Engine.Engine.ViewportManager NoLighting "$bNoLighting);
	}
	else if ( Selection == 8 )
		ChangeFOV(Dir);
	else if ( Selection == 9 )
		ChangeAnisotropy(Dir);
	else if ( Selection == 10 )
	{
		if ( MSAA < 0 )
			return true;
		if ( MSAA == 4 )
			PlayerOwner.ConsoleCommand("SetMSAA 0");
		else
			PlayerOwner.ConsoleCommand("SetMSAA 4");
	}
	else
		return false;

	return true;
}

function bool ProcessLeft()
{
	return ChangeSelection(-1);
}

function bool ProcessRight()
{
	return ChangeSelection(1);
}

function bool ProcessSelection()
{
	return ChangeSelection(1);
}

function DrawValue(canvas Canvas, int X, int Y, bool bEnabled, string[16] EnabledText, string[16] DisabledText)
{
	Canvas.SetPos(X, Y);
	if ( bEnabled )
		Canvas.DrawText(EnabledText, false);
	else
		Canvas.DrawText(DisabledText, false);
}

function DrawTextValue(canvas Canvas, int X, int Y, string[32] Text)
{
	Canvas.SetPos(X, Y);
	Canvas.DrawText(Text, false);
}

function DrawMenu(canvas Canvas)
{
	local int StartX, StartY, Spacing, HelpPanelX;
	local string[32] S;

	DrawBackGround(Canvas, (Canvas.ClipY < 250));
	HelpPanelX = 228;
	Spacing = Clamp(0.04 * Canvas.ClipY, 16, 32);
	StartX = Max(40, 0.5 * Canvas.ClipX - 120);

	DrawTitle(Canvas);
	StartY = Max(36, 0.5 * (Canvas.ClipY - MenuLength * Spacing - 128));
	DrawList(Canvas, false, Spacing, StartX, StartY);

	ReadSettings();

	SetFontBrightness(Canvas, (Selection == 1));
	DrawValue(Canvas, StartX + 152, StartY, bDetailTextures, "On", "Off");
	SetFontBrightness(Canvas, (Selection == 2));
	DrawValue(Canvas, StartX + 152, StartY + Spacing, bTextureFiltering, "Bilinear", "Nearest");
	SetFontBrightness(Canvas, (Selection == 3));
	DrawValue(Canvas, StartX + 152, StartY + 2 * Spacing, bVolumetricLighting, "On", "Off");
	SetFontBrightness(Canvas, (Selection == 4));
	DrawValue(Canvas, StartX + 152, StartY + 3 * Spacing, bShinySurfaces, "On", "Off");
	SetFontBrightness(Canvas, (Selection == 5));
	DrawValue(Canvas, StartX + 152, StartY + 4 * Spacing, bCoronas, "On", "Off");
	SetFontBrightness(Canvas, (Selection == 6));
	DrawValue(Canvas, StartX + 152, StartY + 5 * Spacing, bHighDetailActors, "On", "Off");
	SetFontBrightness(Canvas, (Selection == 7));
	DrawValue(Canvas, StartX + 152, StartY + 6 * Spacing, !bNoLighting, "On", "Off");

	SetFontBrightness(Canvas, (Selection == 8));
	if ( FOVIndex == 0 )
		S = "Auto";
	else
		S = string(FOVValues[FOVIndex]);
	DrawTextValue(Canvas, StartX + 152, StartY + 7 * Spacing, S);

	SetFontBrightness(Canvas, (Selection == 9));
	if ( Anisotropy <= 0 )
		S = "n/a";
	else if ( Anisotropy == 1 )
		S = "Off";
	else
		S = string(Anisotropy)$"x";
	DrawTextValue(Canvas, StartX + 152, StartY + 8 * Spacing, S);

	SetFontBrightness(Canvas, (Selection == 10));
	if ( MSAA < 0 )
		S = "n/a";
	else if ( MSAA == 4 )
		S = "4x MSAA";
	else
		S = "Off";
	DrawTextValue(Canvas, StartX + 152, StartY + 9 * Spacing, S);
	Canvas.DrawColor = Canvas.Default.DrawColor;

	DrawHelpPanel(Canvas, StartY + MenuLength * Spacing, HelpPanelX);
}

defaultproperties
{
	FOVValues(0)=0
	FOVValues(1)=90
	FOVValues(2)=100
	FOVValues(3)=106
	FOVValues(4)=110
	FOVValues(5)=120
	MenuTitle="ADVANCED GRAPHICS"
	MenuList(1)="Detail Textures"
	MenuList(2)="Texture Filtering"
	MenuList(3)="Volumetric Lighting"
	MenuList(4)="Reflections"
	MenuList(5)="Coronas"
	MenuList(6)="High Detail Actors"
	MenuList(7)="Lighting"
	MenuList(8)="Field of View"
	MenuList(9)="Anisotropic Filtering"
	MenuList(10)="Antialiasing"
	HelpMessage(1)="Disable the additional detail texture pass for a substantial speed increase."
	HelpMessage(2)="Use nearest filtering for a possible speed increase at the cost of pixelated textures."
	HelpMessage(3)="Disable volumetric lighting effects for better performance."
	HelpMessage(4)="Disable shiny and reflective surfaces for better performance."
	HelpMessage(5)="Disable light coronas for a small speed increase."
	HelpMessage(6)="Disable high detail actors. The change takes full effect after loading a level."
	HelpMessage(7)="Disable lighting for maximum speed. This greatly changes the appearance of the game."
	HelpMessage(8)="Auto: 90 degrees, wider on widescreen (106 at 16:9). Weapon changes keep this field of view."
	HelpMessage(9)="Sharper textures at an angle (OGLES2 renderer). Higher values may cost speed."
	HelpMessage(10)="4x multisample antialiasing (OGLES2 renderer). Takes effect after restarting the game."
	MenuLength=10
}
