def can_build(env, platform):
    return not env.editor_build  # the editor loads the GDExtension


def configure(env):
    pass
