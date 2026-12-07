using System;
using System.Collections;
using System.Collections.Generic;
using UnityEngine;

namespace DepthTether.Rokid
{
    /// <summary>
    /// In a Windows player build, moves the game window onto the Rokid glasses'
    /// display and makes it borderless fullscreen there. Does nothing in the Editor
    /// (use a Game view sized 3840x1080 or 1920x1080 there).
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("Rokid/Rokid Display Placer")]
    public class RokidDisplayPlacer : MonoBehaviour
    {
        [Tooltip("Fall back to a display whose name contains this text when the DLL cannot find the glasses.")]
        public string displayNameContains = "Rokid";

        [Tooltip("Keep the window on the main display if the glasses' display is not found.")]
        public bool stayIfNotFound = true;

        IEnumerator Start()
        {
#if UNITY_EDITOR
            yield break;
#else
            // Let the first frame present before moving the window.
            yield return null;

            var layout = new List<DisplayInfo>();
            Screen.GetDisplayLayout(layout);
            if (layout.Count == 0) yield break;

            int index = FindRokidDisplay(layout);
            if (index < 0)
            {
                if (!stayIfNotFound) index = 0;
                else
                {
                    Debug.LogWarning("[Rokid] Glasses display not found; window left where it is.");
                    yield break;
                }
            }

            var target = layout[index];
            Debug.Log($"[Rokid] Moving window to '{target.name}' ({target.width}x{target.height})");
            yield return Screen.MoveMainWindowTo(target, Vector2Int.zero);
            Screen.SetResolution(target.width, target.height, FullScreenMode.FullScreenWindow);
#endif
        }

        int FindRokidDisplay(List<DisplayInfo> layout)
        {
            // Preferred: the DLL resolves the display by its EDID name and gives its desktop rect.
            try
            {
                var rect = new int[4];
                if (RokidTrackingNative.RokidTracking_GetDisplayRect(rect) != 0)
                {
                    // DisplayInfo.workArea is in desktop coordinates; match by origin and size.
                    for (int i = 0; i < layout.Count; i++)
                    {
                        var d = layout[i];
                        if (d.workArea.x == rect[0] && d.workArea.y == rect[1] &&
                            d.width == rect[2] && d.height == rect[3])
                            return i;
                    }
                    for (int i = 0; i < layout.Count; i++)
                        if (layout[i].width == rect[2] && layout[i].height == rect[3] &&
                            Math.Abs(layout[i].workArea.x - rect[0]) < 8)
                            return i;
                }
            }
            catch (DllNotFoundException) { }
            catch (EntryPointNotFoundException) { }

            if (!string.IsNullOrEmpty(displayNameContains))
                for (int i = 0; i < layout.Count; i++)
                    if (layout[i].name != null &&
                        layout[i].name.IndexOf(displayNameContains, StringComparison.OrdinalIgnoreCase) >= 0)
                        return i;
            return -1;
        }
    }
}
