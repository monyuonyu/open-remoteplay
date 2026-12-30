module.exports = {
  dependency: {
    platforms: {
      kepler: {
        autolink: {
          RemotePlay: {
            libraryName: 'libRemotePlay.so',
            linkDynamic: true,
            provider: 'application',
            components: [],
            turbomodules: ['RemotePlay'],
          },
        },
      },
    },
  },
};
