using UnityEditor;
using UnityEngine;

namespace DepthTether.Rokid.Editor
{
    static class RokidRigMenu
    {
        [MenuItem("GameObject/Rokid/Stereo Rig", false, 10)]
        static void CreateRig(MenuCommand command)
        {
            var root = new GameObject("Rokid Rig");
            GameObjectUtility.SetParentAndAlign(root, command.context as GameObject);
            root.AddComponent<RokidHeadTracker>();
            var rig = root.AddComponent<RokidStereoRig>();
            rig.EnsureCameras();
            rig.Apply();
            root.AddComponent<RokidDisplayPlacer>();

            rig.leftEye.gameObject.tag = "MainCamera";
            rig.leftEye.gameObject.AddComponent<AudioListener>();

            // Avoid two audio listeners / main cameras in a fresh scene.
            var main = Camera.main;
            if (main != null && main != rig.leftEye && main.transform.root != root.transform)
                Debug.Log("[Rokid] The scene still has another Main Camera; disable it so only the rig renders.", main);

            Undo.RegisterCreatedObjectUndo(root, "Create Rokid Stereo Rig");
            Selection.activeObject = root;
        }
    }
}
